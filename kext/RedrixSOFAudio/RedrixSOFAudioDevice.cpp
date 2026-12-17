#include "RedrixSOFAudioDevice.hpp"
#include <IOKit/IOLib.h>
#include <IOKit/IOTimerEventSource.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODMACommand.h>
#include <libkern/libkern.h>
#include <stdarg.h>

#include "SofIpc.hpp"        // SOF IPC3 wire structs (ADL / ABI 3.22)
#include "RedrixCodecs.hpp"  // RT5682S + MAX98390 register maps / tables

// DMA buffer with bus address (via IODMACommand)
struct DmaBuf {
    IOBufferMemoryDescriptor *md;
    IODMACommand *cmd;
    IOMemoryMap *map;
    UInt64 physAddr;
    void *virtAddr;
    UInt32 size;
};

static DmaBuf *allocDma(UInt32 sz, UInt32 align) {
    mach_vm_address_t mask = ~((UInt64)align - 1);
    auto *md = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, kIOMemoryPhysicallyContiguous | kIOMapInhibitCache, sz, mask);
    if (!md) return nullptr;
    if (md->prepare() != kIOReturnSuccess) { md->release(); return nullptr; }
    auto *cmd = IODMACommand::withSpecification(
        kIODMACommandOutputHost64, 64, sz, IODMACommand::kMapped, 0, 1);
    if (!cmd) { md->complete(); md->release(); return nullptr; }
    if (cmd->setMemoryDescriptor(md) != kIOReturnSuccess) {
        cmd->release(); md->complete(); md->release(); return nullptr;
    }
    IODMACommand::Segment64 seg; UInt32 numSeg = 1; UInt64 offset = 0;
    if (cmd->gen64IOVMSegments(&offset, &seg, &numSeg) != kIOReturnSuccess) {
        cmd->clearMemoryDescriptor(); cmd->release(); md->complete(); md->release(); return nullptr;
    }
    auto *map = md->map(kIOMapInhibitCache);
    if (!map) {
        cmd->clearMemoryDescriptor(); cmd->release(); md->complete(); md->release(); return nullptr;
    }
    auto *b = (DmaBuf *)IOMalloc(sizeof(DmaBuf));
    b->md = md; b->cmd = cmd; b->map = map;
    b->physAddr = seg.fIOVMAddr;
    b->virtAddr = (void *)map->getVirtualAddress();
    b->size = sz;
    bzero(b->virtAddr, sz);
    return b;
}

static void freeDma(DmaBuf *b) {
    if (!b) return;
    if (b->map) b->map->release();
    if (b->cmd) { b->cmd->clearMemoryDescriptor(); b->cmd->release(); }
    if (b->md) { b->md->complete(); b->md->release(); }
    IOFree(b, sizeof(DmaBuf));
}

// Kext module entry
extern "C" kern_return_t RedrixSOFAudio_start(kmod_info_t *ki, void *data);
extern "C" kern_return_t RedrixSOFAudio_stop(kmod_info_t *ki, void *data);
__attribute__((visibility("default")))
KMOD_EXPLICIT_DECL(com.hackintosh.RedrixSOFAudio, "1.1.5", RedrixSOFAudio_start, RedrixSOFAudio_stop)
kern_return_t RedrixSOFAudio_start(kmod_info_t *ki, void *data) { return KERN_SUCCESS; }
kern_return_t RedrixSOFAudio_stop(kmod_info_t *ki, void *data) { return KERN_SUCCESS; }

// Embedded firmware
extern "C" const unsigned char sof_fw_data[];
extern "C" const unsigned long long sof_fw_size;

// ========== HDA / DSP Register Definitions ==========

// BAR0 (HDA controller)
#define HDA_GCAP            0x00
#define HDA_GCTL            0x08
#define HDA_INTCTL          0x20
#define SD_BASE             0x80
#define SD_SIZE             0x20
#define SD_CTL_SRST         0x01
#define SD_CTL_RUN          0x02
#define SD_CTL_IOCE         0x04
#define SD_REG_STS          0x03
#define SD_REG_CBL          0x08
#define SD_REG_LVI          0x0C
#define SD_REG_FMT          0x12
#define SD_REG_BDLPL        0x18
#define SD_REG_BDLPU        0x1C
#define HDA_CL_STREAM_FMT   0x40

// PP/SPIB/ML capability IDs
#define HDA_CAP_ML_ID       0x02    // Multi-Link capability
#define HDA_CAP_PP_ID       0x03
#define HDA_CAP_SPIB_ID     0x04
#define PP_PPCTL            0x04
#define PP_PPCTL_GPROCEN    (1U << 30)

// Multi-Link registers (from HDA spec, Multi-Link capability)
#define ML_MLCD             0x04    // Multi-Link Count (minus 1)
#define ML_LINK_BASE        0x40    // First link entry offset from mlcap
#define ML_LINK_INTERVAL    0x40    // Size of each link entry
#define ML_LCAP             0x00    // Link Capability
#define ML_LCTL             0x04    // Link Control
#define ML_LOSIDV           0x08    // Link Output Stream ID Validation

// BAR4 (DSP)
#define DSP_ADSPCS          0x04
#define DSP_ADSPIC          0x08
#define ADSPCS_CRST(cm)     ((cm) << 0)
#define ADSPCS_CSTALL(cm)   ((cm) << 8)
#define ADSPCS_SPA(cm)      ((cm) << 16)
#define ADSPCS_CPA(cm)      ((cm) << 24)
// ADL/TGL: only DSP core 0 is host-managed (Linux tgl_chip_info: cores_num=4,
// init_core_mask=BIT(0), host_managed_cores_mask=BIT(0)).  CNL/CML had
// host_managed_cores_mask=0xF — powering/polling all four cores here leaves
// CPA=0x1 (cores 1-3 never come up) and the poll for 0xF times out.
#define ADSP_HOST_CORES     0x1

// CNL IPC registers (BAR4)
#define IPC_HIPCTDR         0xC0
#define IPC_HIPCTDA         0xC4
#define IPC_HIPCIDR         0xD0
#define IPC_HIPCIDA         0xD4
#define IPC_HIPCCTL         0xE8
#define IPC_BUSY            (1U << 31)
#define IPC_DONE            (1U << 31)

// Vendor Specific Registers
#define HDA_VS_SDXDPIB_XBASE    0x1084  // DPIB register base (playback position)
#define HDA_VS_SDXDPIB_XINTERVAL 0x20   // DPIB register interval per stream
#define HDA_VS_EM2          0x1030  // Extended Mode 2

// PCI Config registers
#define PCI_TCSEL           0x44    // Traffic Class Select

// ---------------------------------------------------------------------------
// Redrix (HP Elite Dragonfly Chromebook, Alder Lake) hardware ids
//   audio function : 00:1f.3  8086:51c8   (HDA + SOF DSP: BAR0 / BAR4)
//   codec I2C bus  : 00:15.0  8086:51e8   (LPSS I2C0, DesignWare)
//   on that bus    : RT5682S @0x1A  +  4 x MAX98390 @0x3A/0x3B/0x38/0x39
// ---------------------------------------------------------------------------
#define REDRIX_PCI_VID      0x8086
#define REDRIX_PCI_DID      0x51c8
#define REDRIX_I2C_DID      0x51e8

// DesignWare I2C controller registers (BAR0 of PCI 8086:51e8)
#define DW_IC_CON           0x00
#define DW_IC_TAR           0x04
#define DW_IC_DATA_CMD      0x10
#define DW_IC_FS_SCL_HCNT   0x1C
#define DW_IC_FS_SCL_LCNT   0x20
#define DW_IC_INTR_MASK     0x30
#define DW_IC_RAW_INTR_STAT 0x34
#define DW_IC_CLR_INTR      0x40
#define DW_IC_CLR_TX_ABRT   0x54
#define DW_IC_ENABLE        0x6C
#define DW_IC_STATUS        0x70
#define DW_IC_TXFLR         0x74
#define DW_IC_RXFLR         0x78
#define DW_IC_ENABLE_STATUS 0x9C
#define DW_IC_STATUS_TFNF   (1U << 1)  // TX FIFO not full
#define DW_IC_STATUS_RFNE   (1U << 3)  // RX FIFO not empty
#define DW_IC_STATUS_TFE    (1U << 2)  // TX FIFO empty
#define DW_IC_DATA_CMD_READ    0x0100   // read command
#define DW_IC_DATA_CMD_STOP    0x0200   // stop after this byte
#define DW_IC_DATA_CMD_RESTART 0x0400   // restart before this byte
#define DW_IC_RAW_TX_ABRT   (1U << 6)   // RAW_INTR_STAT: TX abort

// RT5682S I2C address and key registers (16-bit reg / 16-bit value)
#define RT5682S_I2C_ADDR    0x1A
#define RT5682S_DEVICE_ID   0x00FF
#define RT5682S_ID_VALUE    0x6749
#define RT5682S_RESET       0x0000

// MAX98390 (4 smart speaker amps; 16-bit reg / 8-bit value)
#define MAX98390_ADDR_WOOFER_R  0x3A    // MXW0  Right  woofer
#define MAX98390_ADDR_WOOFER_L  0x3B    // MXW1  Left   woofer
#define MAX98390_ADDR_TWEETER_R 0x38    // MXW2  Tweeter Right
#define MAX98390_ADDR_TWEETER_L 0x39    // MXW3  Tweeter Left
#define MAX98390_NUM_AMPS       4
#define MAX98390_REV_ID_REG     0x24FF
#define MAX98390_REV_ID_VALUE   0x42

// SRAM
#define SRAM_WIN(n)         (0x80000 + (n) * 0x20000)
#define MBOX_UPLINK         0x81000
#define ROM_STATUS          0x80000
#define FSR_FW_ENTERED      0x5
#define FSR_INIT_DONE       0x1

// ROM IPC
#define ROM_IPC_CONTROL     0x01000000
#define ROM_IPC_PURGE_FW    0x00004000

// IPC commands
#define SOF_IPC_FW_READY    0x70000000
#define SOF_IPC_EXT_WINDOW  1
#define SOF_IPC_REGION_DOWNBOX  0
#define SOF_IPC_REGION_UPBOX    1

// SOF IPC message structs: see SofIpc.hpp (sof_ipc_pcm_params, sof_ipc_dai_config, ...)
// PCM_PARAMS (sof_ipc_pcm_params) frame format / direction field values
#define FRAME_S16    0
#define FRAME_S32    2
#define DIR_PLAYBACK 0
#define DIR_CAPTURE  1

// ---------------------------------------------------------------------------
// ADL topology graph (Redrix).  Three pipelines:
//   P1  SSP1.OUT  speakers  : HOST -> BUF -> DAI(SSP1, s32le)  [4x MAX98390]
//   P2  SSP0.OUT  headset   : HOST -> BUF -> DAI(SSP0, s24le)  [RT5682S]
//   P3  DMIC0.IN  capture   : DAI(DMIC, s32le) -> BUF -> HOST  [DMIC, 4ch]
// Component ids are self-assigned (the FW only needs a consistent graph);
// they follow the ADL topology's period (1000us) and buffer caps (0x71).
// ---------------------------------------------------------------------------
#define PIPE_SPK_ID      1
#define PIPE_SPK_SCHED   10
#define PIPE_SPK_HOST    11
#define PIPE_SPK_BUF     12
#define PIPE_SPK_DAI     13

#define PIPE_HP_ID       2
#define PIPE_HP_SCHED    20
#define PIPE_HP_HOST     21
#define PIPE_HP_BUF      22
#define PIPE_HP_DAI      23

#define PIPE_DMIC_ID     3
#define PIPE_DMIC_SCHED  30
#define PIPE_DMIC_HOST   31
#define PIPE_DMIC_BUF    32
#define PIPE_DMIC_DAI    33

// firmware-side buffer size per pipeline (>= the 16384-byte host period)
#define PIPE_BUF_SIZE    19200

// --- DAI_CONFIG numbers, from the ADL topology hw_configs ---------------
// SSP0-Codec (RT5682S): I2S, 24 bit, mclk 19.2M, bclk 2.4M, 2 slots, width 25
#define SSP0_MCLK_RATE   19200000
#define SSP0_BCLK_RATE   2400000
#define SSP0_TDM_SLOTS   2
#define SSP0_SLOT_WIDTH  25
#define SSP0_VALID_BITS  24
#define SSP0_CLKS_CTRL   SOF_SSP_CLKCTRL_BCLK_ES      // topology token 500 = 0x80

// SSP1-Codec (4x MAX98390): DSP_B, 32 bit, mclk 19.2M, bclk 6.144M, 4 slots
#define SSP1_MCLK_RATE   19200000
#define SSP1_BCLK_RATE   6144000
#define SSP1_TDM_SLOTS   4
#define SSP1_SLOT_WIDTH  32
#define SSP1_VALID_BITS  32
#define SSP1_CLKS_CTRL   0

struct HdaBdlEntry {
    UInt32 addrLow, addrHigh, size, ioc;
} __attribute__((packed));

OSDefineMetaClassAndStructors(RedrixSOFAudioDevice, IOService)

// ========== Register helpers ==========
static inline UInt32 rd32(volatile UInt8 *b, UInt32 o) { return *(volatile UInt32*)(b+o); }
static inline void   wr32(volatile UInt8 *b, UInt32 o, UInt32 v) { *(volatile UInt32*)(b+o) = v; }
static inline UInt16 rd16(volatile UInt8 *b, UInt32 o) { return *(volatile UInt16*)(b+o); }
static inline void   wr16(volatile UInt8 *b, UInt32 o, UInt16 v) { *(volatile UInt16*)(b+o) = v; }
static inline UInt8  rd8(volatile UInt8 *b, UInt32 o)  { return *(volatile UInt8*)(b+o); }
static inline void   wr8(volatile UInt8 *b, UInt32 o, UInt8 v)  { *(volatile UInt8*)(b+o) = v; }

static bool poll32(volatile UInt8 *b, UInt32 o, UInt32 mask, UInt32 val, UInt32 usec) {
    for (UInt32 t = 0; t < usec; t += 500) {
        if ((rd32(b, o) & mask) == val) return true;
        IODelay(500);
    }
    return false;
}

// Stream reset helper
static void streamReset(volatile UInt8 *hda, UInt32 sd) {
    wr8(hda, sd, 0); wr8(hda, sd + 2, 0); IODelay(100);
    wr8(hda, sd, SD_CTL_SRST);
    for (int t = 0; t < 300; t++) { if (rd8(hda, sd) & SD_CTL_SRST) break; IODelay(10); }
    wr8(hda, sd, 0);
    for (int t = 0; t < 300; t++) { if (!(rd8(hda, sd) & SD_CTL_SRST)) break; IODelay(10); }
    wr8(hda, sd + SD_REG_STS, 0x1C);
}

// Power states for sleep/wake
static IOPMPowerState sPowerStates[2] = {
    { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
    { 1, kIOPMDeviceUsable | kIOPMPowerOn, kIOPMPowerOn, kIOPMPowerOn, 0, 0, 0, 0, 0, 0, 0, 0 }
};

// ========== IOService ==========

bool RedrixSOFAudioDevice::init(OSDictionary *d) {
    if (!IOService::init(d)) return false;
    pciDevice = nullptr; hdaBarMap = nullptr; dspBarMap = nullptr;
    hdaBase = nullptr; dspBase = nullptr;
    ppCap = 0; spibCap = 0;
    sIdx = 0; sTag = 0; sd = 0;
    capIdx = 0; capTag = 0; capSd = 0;
    outboxOff = 0;
    hwReady = false; isPlaying = false; isCapturing = false;
    lastJackState = false; jackTimer = nullptr;
    commandGate = nullptr; rootDomain = nullptr; powerNotifier = nullptr;
    sharedDmaBuf = nullptr; sharedBdlBuf = nullptr;
    capDmaBuf = nullptr; capBdlBuf = nullptr;
    flagsBuf = nullptr;
    i2cPciDevice = nullptr; i2cBarMap = nullptr; i2cBase = nullptr; i2cTarget = 0;
    max98390MuteState = false;
    stageTrace[0] = 0;
    return true;
}

void RedrixSOFAudioDevice::free() {
    IOService::free();
}

IOService *RedrixSOFAudioDevice::probe(IOService *provider, SInt32 *score) {
    if (!IOService::probe(provider, score)) return nullptr;
    IOPCIDevice *pci = OSDynamicCast(IOPCIDevice, provider);
    if (!pci) return nullptr;
    if (pci->configRead16(kIOPCIConfigVendorID) != REDRIX_PCI_VID ||
        pci->configRead16(kIOPCIConfigDeviceID) != REDRIX_PCI_DID) return nullptr;
    provider->setProperty("Redrix-Probe", "matched");
    return this;
}

bool RedrixSOFAudioDevice::start(IOService *provider) {
    if (!IOService::start(provider)) return false;
    pciDevice = OSDynamicCast(IOPCIDevice, provider);
    if (!pciDevice) return false;
    pciDevice->retain();
    stage("start: provider ok");

    if (!pciDevice->open(this)) {
        setProperty("Status", "FAILED: PCI open");
        stage("start: FAILED pci open");
        goto fail;
    }
    stage("start: pci open ok");

    pciDevice->setIOEnable(true);
    pciDevice->setBusMasterEnable(true);
    pciDevice->setMemoryEnable(true);

    // Full D3→D0 power cycle (like Linux SOF does on probe)
    {
        UInt16 pmcsr = pciDevice->configRead16(0x54);
        // Force into D3 first
        pciDevice->configWrite16(0x54, (pmcsr & ~0x3) | 0x3);
        IOSleep(50); // D3 settle
        // Then back to D0
        pciDevice->configWrite16(0x54, pmcsr & ~0x3);
        IOSleep(50); // D0 settle
        // Re-enable bus master after power cycle
        pciDevice->setBusMasterEnable(true);
        pciDevice->setMemoryEnable(true);
    }

    // TCSEL: clear TC bits [2:0] to TC0 (like Linux snd_intel_dsp_driver_probe)
    {
        UInt8 tcsel = pciDevice->configRead8(PCI_TCSEL);
        pciDevice->configWrite8(PCI_TCSEL, tcsel & ~0x07);
    }
    // Disable PCI interrupt (CMD bit 10)
    {
        UInt16 cmd = pciDevice->configRead16(0x04);
        pciDevice->configWrite16(0x04, cmd | 0x0400);
    }

    hdaBarMap = pciDevice->mapDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0);
    dspBarMap = pciDevice->mapDeviceMemoryWithRegister(kIOPCIConfigBaseAddress4);
    if (!hdaBarMap || !dspBarMap) {
        setProperty("Status", "FAILED: BAR map");
        stage("start: FAILED bar map");
        goto fail;
    }
    hdaBase = (volatile UInt8 *)hdaBarMap->getVirtualAddress();
    dspBase = (volatile UInt8 *)dspBarMap->getVirtualAddress();
    stage("start: bars mapped");

    if (!initDSP()) {
        setProperty("Status", "FAILED: DSP init");
        stage("start: FAILED initDSP");
        goto fail;
    }
    stage("start: initDSP ok");

    // Create the commandGate BEFORE registering for PM / installing event
    // sources. All hw-touching paths (setPowerState, UserClient methods,
    // WillSleep message) serialize through this gate.
    if (getWorkLoop()) {
        commandGate = IOCommandGate::commandGate(this);
        if (commandGate) {
            getWorkLoop()->addEventSource(commandGate);
        }
    }

    // Power management
    PMinit();
    registerPowerDriver(this, sPowerStates, 2);
    provider->joinPMtree(this);

    // Subscribe to system-wide power events via gIOGeneralInterest. This is
    // the ONLY way to receive kIOMessageSystemWillSleep and
    // kIOPMMessageClamshellStateChange; registerInterestedDriver only
    // delivers PM-state messages like
    // kIOMessageDeviceWillPowerOff, *not* the system-wide ones we need.
    rootDomain = getPMRootDomain();
    if (rootDomain) {
        powerNotifier = rootDomain->registerInterest(
            gIOGeneralInterest, &sPowerInterestHandler, this, nullptr);
    }

    // Jack detection polling timer (every 500ms). Runs on the same workloop
    // as commandGate, so it is naturally serialized with PM and UserClient
    // paths — no extra lock needed.
    jackTimer = IOTimerEventSource::timerEventSource(this,
        OSMemberFunctionCast(IOTimerEventSource::Action, this, &RedrixSOFAudioDevice::jackPoll));
    if (jackTimer && getWorkLoop()) {
        getWorkLoop()->addEventSource(jackTimer);
        jackTimer->setTimeoutMS(500);
    }

    // Coordination flag page (see kRedrixSOF_MemFlags). One 4 KiB page, zero
    // initialised. Page-aligned for cheap plugin-side mmap semantics.
    flagsBuf = IOBufferMemoryDescriptor::inTaskWithOptions(
        kernel_task, kIODirectionInOut, PAGE_SIZE, PAGE_SIZE);
    if (flagsBuf) {
        flagsBuf->prepare();
        bzero(flagsBuf->getBytesNoCopy(), PAGE_SIZE);
    }

    stage("start: registering service");
    registerService();
    stage("start: exit ok");
    return true;

fail:
    if (hdaBarMap) { hdaBarMap->release(); hdaBarMap = nullptr; }
    if (dspBarMap) { dspBarMap->release(); dspBarMap = nullptr; }
    if (pciDevice) { pciDevice->release(); pciDevice = nullptr; }
    return false;
}

// ==================== I2C bus (LPSS DesignWare) ====================
//
// Redrix: all five codecs sit on LPSS I2C0 (PCI 8086:51e8, 00:15.0):
//   RT5682S  @ 0x1A        (headset codec, 16-bit reg / 16-bit value)
//   MAX98390 @ 0x3A 0x3B 0x38 0x39  (speaker amps, 16-bit reg / 8-bit value)
// DW_IC_TAR may only be written while the controller is disabled, so every
// transaction starts with i2cSelect() which switches the target if needed.

bool RedrixSOFAudioDevice::initI2C() {
    if (i2cBase) return true;      // already initialised (RT5682S and amps share it)

    // Find the Intel LPSS I2C0 controller (PCI 8086:51e8)
    if (!i2cPciDevice) {
        OSDictionary *match = IOService::serviceMatching("IOPCIDevice");
        OSIterator *iter = IOService::getMatchingServices(match);
        if (iter) {
            IOService *svc;
            while ((svc = (IOService *)iter->getNextObject())) {
                IOPCIDevice *pci = OSDynamicCast(IOPCIDevice, svc);
                if (pci && pci->configRead16(kIOPCIConfigVendorID) == REDRIX_PCI_VID &&
                    pci->configRead16(kIOPCIConfigDeviceID) == REDRIX_I2C_DID) {
                    i2cPciDevice = pci;
                    i2cPciDevice->retain();
                    break;
                }
            }
            iter->release();
        }
        if (match) match->release();
    }
    if (!i2cPciDevice) { setProperty("I2C", "PCI 8086:51e8 not found"); return false; }

    // Power up I2C controller: D0 state, bus master, memory enable
    i2cPciDevice->setBusMasterEnable(true);
    i2cPciDevice->setMemoryEnable(true);
    i2cPciDevice->setIOEnable(true);
    // Force D0 power state (PMCSR offset varies, try 0x80 for LPSS)
    { UInt16 pmcsr = i2cPciDevice->configRead16(0x80);
      if (pmcsr & 0x3) { // if not D0
          i2cPciDevice->configWrite16(0x80, pmcsr & ~0x3); // set D0
          IOSleep(10);
      }
    }
    if (!i2cBarMap) i2cBarMap = i2cPciDevice->mapDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0);
    if (!i2cBarMap) { setProperty("I2C", "BAR0 map failed"); return false; }
    i2cBase = (volatile UInt8 *)i2cBarMap->getVirtualAddress();

    // LPSS private registers: reset and unreset (offset 0x200 + 0x04)
    wr32(i2cBase, 0x204, 0);         // Assert reset
    IODelay(1000);
    wr32(i2cBase, 0x204, 3);         // Deassertion: FUNC + IDMA
    IODelay(1000);

    // Disable controller
    wr32(i2cBase, DW_IC_ENABLE, 0);
    for (int t = 0; t < 100; t++) { if (!(rd32(i2cBase, DW_IC_ENABLE_STATUS) & 1)) break; IODelay(100); }

    // Configure: fast mode (400kHz), master, 7-bit addr, restart enable
    wr32(i2cBase, DW_IC_CON, 0x65);
    // Fast mode SCL timing (for ~120MHz LPSS clock)
    wr32(i2cBase, DW_IC_FS_SCL_HCNT, 0x003C);
    wr32(i2cBase, DW_IC_FS_SCL_LCNT, 0x0082);
    // Target address: headset codec first
    wr32(i2cBase, DW_IC_TAR, RT5682S_I2C_ADDR);
    i2cTarget = RT5682S_I2C_ADDR;
    // Disable all interrupts
    wr32(i2cBase, DW_IC_INTR_MASK, 0);

    // Enable controller
    wr32(i2cBase, DW_IC_ENABLE, 1);
    for (int t = 0; t < 100; t++) { if (rd32(i2cBase, DW_IC_ENABLE_STATUS) & 1) break; IODelay(100); }

    // Diagnostic: dump I2C controller state
    { char d[128]; snprintf(d, sizeof(d), "CON=0x%x TAR=0x%x STAT=0x%x EN=0x%x",
        rd32(i2cBase, DW_IC_CON), rd32(i2cBase, DW_IC_TAR),
        rd32(i2cBase, DW_IC_STATUS), rd32(i2cBase, DW_IC_ENABLE_STATUS));
      setProperty("I2C-Regs", d); }
    setProperty("I2C", "OK");
    return true;
}

// Point the controller at a different slave address (DW_IC_TAR is only
// writable while DW_IC_ENABLE == 0, like Linux i2c-dw does).
bool RedrixSOFAudioDevice::i2cSelect(UInt16 addr) {
    if (!i2cBase) return false;
    if (i2cTarget == addr) return true;

    wr32(i2cBase, DW_IC_ENABLE, 0);
    for (int t = 0; t < 100; t++) { if (!(rd32(i2cBase, DW_IC_ENABLE_STATUS) & 1)) break; IODelay(10); }
    wr32(i2cBase, DW_IC_TAR, addr);
    wr32(i2cBase, DW_IC_ENABLE, 1);
    for (int t = 0; t < 100; t++) { if (rd32(i2cBase, DW_IC_ENABLE_STATUS) & 1) break; IODelay(10); }
    i2cTarget = addr;
    return true;
}

// One (combined) transaction: write wlen bytes, then read rlen bytes.
// Returns false on a DesignWare TX abort.
bool RedrixSOFAudioDevice::i2cXfer(UInt16 addr, const UInt8 *wbuf, UInt32 wlen,
                                   UInt8 *rbuf, UInt32 rlen) {
    if (!i2cBase) return false;
    if (!i2cSelect(addr)) return false;

    // clear stale state
    rd32(i2cBase, DW_IC_CLR_TX_ABRT);
    rd32(i2cBase, DW_IC_CLR_INTR);
    for (int d = 0; d < 16 && rd32(i2cBase, DW_IC_RXFLR) > 0; d++)
        rd32(i2cBase, DW_IC_DATA_CMD);
    for (int t = 0; t < 1000; t++) { if (rd32(i2cBase, DW_IC_STATUS) & DW_IC_STATUS_TFE) break; IODelay(10); }

    // write phase
    for (UInt32 i = 0; i < wlen; i++) {
        for (int t = 0; t < 1000; t++) { if (rd32(i2cBase, DW_IC_STATUS) & DW_IC_STATUS_TFNF) break; IODelay(10); }
        UInt32 cmd = wbuf[i];
        if (rlen == 0 && i == wlen - 1) cmd |= DW_IC_DATA_CMD_STOP;
        wr32(i2cBase, DW_IC_DATA_CMD, cmd);
    }

    // read phase (RESTART on the first byte, STOP on the last)
    for (UInt32 i = 0; i < rlen; i++) {
        for (int t = 0; t < 1000; t++) { if (rd32(i2cBase, DW_IC_STATUS) & DW_IC_STATUS_TFNF) break; IODelay(10); }
        UInt32 cmd = DW_IC_DATA_CMD_READ;
        if (i == 0) cmd |= DW_IC_DATA_CMD_RESTART;
        if (i == rlen - 1) cmd |= DW_IC_DATA_CMD_STOP;
        wr32(i2cBase, DW_IC_DATA_CMD, cmd);
    }

    if (rlen) {
        for (UInt32 i = 0; i < rlen; i++) {
            for (int t = 0; t < 1000; t++) { if (rd32(i2cBase, DW_IC_RXFLR) > 0) break; IODelay(10); }
            rbuf[i] = (UInt8)rd32(i2cBase, DW_IC_DATA_CMD);
        }
    } else {
        for (int t = 0; t < 1000; t++) { if (rd32(i2cBase, DW_IC_STATUS) & DW_IC_STATUS_TFE) break; IODelay(10); }
        IODelay(100);
    }

    bool ok = (rd32(i2cBase, DW_IC_RAW_INTR_STAT) & DW_IC_RAW_TX_ABRT) == 0;
    if (!ok) rd32(i2cBase, DW_IC_CLR_TX_ABRT);
    return ok;
}

// --- RT5682S 16/16-bit register access -------------------------------------

bool RedrixSOFAudioDevice::i2cWrite16At(UInt16 addr, UInt16 reg, UInt16 val) {
    UInt8 b[4] = { (UInt8)(reg >> 8), (UInt8)(reg & 0xFF),
                   (UInt8)(val >> 8), (UInt8)(val & 0xFF) };
    return i2cXfer(addr, b, 4, NULL, 0);
}

UInt16 RedrixSOFAudioDevice::i2cRead16At(UInt16 addr, UInt16 reg) {
    UInt8 w[2] = { (UInt8)(reg >> 8), (UInt8)(reg & 0xFF) };
    UInt8 r[2] = { 0, 0 };
    if (!i2cXfer(addr, w, 2, r, 2)) return 0xFFFF;
    return ((UInt16)r[0] << 8) | r[1];
}

// read-modify-write, like Linux regmap_update_bits()
void RedrixSOFAudioDevice::rt5682sUpdateBits(UInt16 reg, UInt16 mask, UInt16 val) {
    UInt16 cur = i2cRead16(reg);
    UInt16 out = (UInt16)((cur & ~mask) | (val & mask));
    if (out != cur) i2cWrite16(reg, out);
}

// --- MAX98390 16/8-bit register access -------------------------------------

bool RedrixSOFAudioDevice::max98390Write(UInt16 addr, UInt16 reg, UInt8 val) {
    UInt8 b[3] = { (UInt8)(reg >> 8), (UInt8)(reg & 0xFF), val };
    return i2cXfer(addr, b, 3, NULL, 0);
}

bool RedrixSOFAudioDevice::max98390Read(UInt16 addr, UInt16 reg, UInt8 *val) {
    UInt8 w[2] = { (UInt8)(reg >> 8), (UInt8)(reg & 0xFF) };
    UInt8 r = 0;
    if (!i2cXfer(addr, w, 2, &r, 1)) return false;
    *val = r;
    return true;
}

void RedrixSOFAudioDevice::max98390UpdateBits(UInt16 addr, UInt16 reg, UInt8 mask, UInt8 val) {
    UInt8 cur = 0;
    if (!max98390Read(addr, reg, &cur)) return;
    UInt8 out = (UInt8)((cur & ~mask) | (val & mask));
    if (out != cur) max98390Write(addr, reg, out);
}

// ==================== RT5682S headset codec ====================
//
// Ported from sound/soc/codecs/rt5682s.c (rt5682s_i2c_probe, rt5682s_reset,
// rt5682s_apply_patch_list, rt5682s_calibrate, rt5682s_set_jack_detect,
// rt5682s_set_dai_fmt, rt5682s_hw_params, rt5682s_set_tdm_slot,
// rt5682s_hp_amp_event, rt5682s_set_component_pll/sysclk).

void RedrixSOFAudioDevice::rt5682sCalibrate() {
    // rt5682s_calibrate(): rt5682s.c:3008-3049
    for (unsigned i = 0; i < sizeof(rt5682s_calib_pre) / sizeof(rt5682s_calib_pre[0]); i++) {
        if (i == 1) IOSleep(15);       // usleep_range(15000, 20000) before 0xfa80
        i2cWrite16(rt5682s_calib_pre[i].reg, rt5682s_calib_pre[i].val);
    }
    // poll HP_CALIB_ST_1 bit15 clear (max 60 x 10ms)
    for (int t = 0; t < 60; t++) {
        if (!(i2cRead16(RT5682S_REG_HP_CALIB_ST_1) & 0x8000)) break;
        IOSleep(10);
    }
    for (unsigned i = 0; i < sizeof(rt5682s_calib_post) / sizeof(rt5682s_calib_post[0]); i++)
        i2cWrite16(rt5682s_calib_post[i].reg, rt5682s_calib_post[i].val);
}

void RedrixSOFAudioDevice::rt5682sInitJackDetect() {
    // rt5682s_set_jack_detect(), JD1 branch (rt5682s.c:959-998)
    rt5682sUpdateBits(RT5682S_REG_CBJ_CTRL_5, 0x0700, 0x0600);   // JD_FAST_OFF_SRC = JDH
    rt5682sUpdateBits(RT5682S_REG_CBJ_CTRL_2, 0x0070, 0x0040);   // EXT_JD_SRC = MANUAL
    rt5682sUpdateBits(RT5682S_REG_CBJ_CTRL_1,
                      0x8000 | 0x1000 | 0x0100 | 0x0002,        // EMB_JD | DET_TYPE | POL_FAST_OFF | MIC_CAP
                      0x8000 | 0x1000 | 0x0000 | 0x0002);       // EMB_JD_EN | DET_TYPE | POL_LOW | MIC_CAP_HS
    rt5682sUpdateBits(RT5682S_REG_SAR_IL_CMD_1, 0x1000, 0x1000);  // SAR_POW_EN
    rt5682sUpdateBits(RT5682S_REG_GPIO_CTRL_1, 0xC000, 0x4000);   // GP1 = IRQ
    rt5682sUpdateBits(RT5682S_REG_PWR_ANLG_3, 0x0001, 0x0001);    // PWR_BGLDO
    rt5682sUpdateBits(RT5682S_REG_PWR_ANLG_2, 0x0001, 0x0001);    // PWR_JD enable
    rt5682sUpdateBits(RT5682S_REG_RC_CLK_CTRL, 0xC000, 0xC000);   // POW_IRQ | POW_JDH
    rt5682sUpdateBits(RT5682S_REG_IRQ_CTRL_2, 0xA000, 0x8000);    // JD1_EN, JD1_POL_NOR
    // 4-button headset button windows (btndet_delay = 16)
    rt5682sUpdateBits(RT5682S_REG_4BTN_IL_CMD_4, 0x7F7F, (16 << 8) | 16);
    rt5682sUpdateBits(RT5682S_REG_4BTN_IL_CMD_5, 0x7F7F, (16 << 8) | 16);
    rt5682sUpdateBits(RT5682S_REG_4BTN_IL_CMD_6, 0x7F7F, (16 << 8) | 16);
    rt5682sUpdateBits(RT5682S_REG_4BTN_IL_CMD_7, 0x7F7F, (16 << 8) | 16);
}

void RedrixSOFAudioDevice::rt5682sInitDai() {
    // set_dai_fmt(): I2S, codec is BCLK/FSYNC consumer (SSP0 is the master)
    rt5682sUpdateBits(RT5682S_REG_I2S1_SDP, 0x0007, 0x0000);        // I2S_DF = I2S
    rt5682sUpdateBits(RT5682S_REG_TDM_TCON_CTRL_1, 0x0001, 0x0000); // TDM_MS = slave
    rt5682sUpdateBits(RT5682S_REG_TDM_TCON_CTRL_1, 0xB800, 0x0000); // TDM DF=I2S, S_BP=normal
    rt5682sUpdateBits(RT5682S_REG_TDM_TCON_CTRL_1, 0x0002, 0x0000); // TDM_M_LP = normal
    // hw_params(): 24-bit, stereo
    rt5682sUpdateBits(RT5682S_REG_I2S1_SDP, 0x0070, 0x0020);        // I2S1_DL_24
    rt5682sUpdateBits(RT5682S_REG_I2S1_SDP, 0x0080, 0x0000);        // mono off
    // set_tdm_slot(slots=2, slot_width=24): 2ch (no bits), TDM_CL_24, TX/RX_CHL_24
    rt5682sUpdateBits(RT5682S_REG_TDM_CTRL, 0x3303, 0x0000);
    rt5682sUpdateBits(RT5682S_REG_TDM_TCON_CTRL_1, 0x0030, 0x0020); // TDM_CL_24
    rt5682sUpdateBits(RT5682S_REG_I2S1_SDP, 0x7700, 0x2200);        // TX_CHL_24 | RX_CHL_24
    rt5682sUpdateBits(RT5682S_REG_TDM_ADDA_CTRL_2, 0x0080, 0x0000); // TDM_EN = 0 (no masks)
}

bool RedrixSOFAudioDevice::initRT5682S() {
    if (!initI2C()) return false;

    // rt5682s_i2c_probe(): usleep_range(50000, 55000) before the ID read
    IOSleep(60);

    UInt16 devId = i2cRead16(RT5682S_REG_DEVICE_ID);
    { char d[64]; snprintf(d, sizeof(d), "0x%04x", devId); setProperty("RT5682-ID", d); }
    if (devId != RT5682S_ID_VALUE) { setProperty("RT5682", "Wrong device ID"); return false; }

    // reset + patch list
    i2cWrite16(RT5682S_REG_RESET, 0x0000);
    IODelay(500);
    for (unsigned i = 0; i < sizeof(rt5682s_patch_list) / sizeof(rt5682s_patch_list[0]); i++)
        i2cWrite16(rt5682s_patch_list[i].reg, rt5682s_patch_list[i].val);

    // probe: DLDO current limit, settle, calibrate, then the post-calibration tail
    rt5682sUpdateBits(RT5682S_REG_PWR_DIG_2, 0x0080, 0x0000);       // DLDO_I_LIMIT_DIS
    IOSleep(22);
    rt5682sCalibrate();
    rt5682sUpdateBits(RT5682S_REG_MICBIAS_2, 0x0300, 0x0100);       // PWR_CLK25M_PD | PWR_CLK1M_PU
    rt5682sUpdateBits(RT5682S_REG_PWR_ANLG_1, 0x0080, 0x0080);      // PWR_BG
    rt5682sUpdateBits(RT5682S_REG_HP_LOGIC_CTRL_2, 0x0003, 0x0003); // HP_SIG_SRC_1BIT_CTL
    rt5682sUpdateBits(RT5682S_REG_HP_CHARGE_PUMP_2, 0x0300, 0x0200); // PM_HP_HV
    rt5682sUpdateBits(RT5682S_REG_HP_AMP_DET_CTL_1, 0x0070, 0x0020); // CP_SW_SIZE_M

    rt5682sInitJackDetect();
    rt5682sInitDai();

    // Jack-detect read-back diagnostic (what actually landed in the codec):
    //   CBJ_CTRL_1 @0x10, CBJ_CTRL_2 @0x11, IRQ_CTRL_2 @0xB7, AJD1_CTRL @0xF0
    //   expected: CBJ1 bits 15,12,1 set (0x9002-ish), CBJ2 EXT_JD_SRC=4,
    //   IRQ2 JD1_EN=1 (0x8000), AJD1 bit4 (JDH_RS) = 1 when nothing is plugged.
    { char d[96];
      snprintf(d, sizeof(d), "CBJ1=0x%04x CBJ2=0x%04x IRQ2=0x%04x AJD1=0x%04x",
               i2cRead16(RT5682S_REG_CBJ_CTRL_1), i2cRead16(RT5682S_REG_CBJ_CTRL_2),
               i2cRead16(RT5682S_REG_IRQ_CTRL_2), i2cRead16(RT5682S_REG_AJD1_CTRL));
      setProperty("RT5682-JD", d); }

    // output routing: DAC1 MIX DAC1 switches on, DAC L1/R1 source = DAC1
    rt5682sUpdateBits(RT5682S_REG_AD_DA_MIXER, 0x4000 | 0x0040, 0x4000 | 0x0040);
    rt5682sUpdateBits(RT5682S_REG_A_DAC1_MUX, 0x0011, 0x0011);

    setProperty("RT5682", "Init OK");
    return true;
}

// Soft mute / unmute of the headphone amp (HP_CTRL_1 L/R mute bits)
void RedrixSOFAudioDevice::rt5682sMute(bool mute) {
    if (!i2cBase) return;
    rt5682sUpdateBits(RT5682S_REG_HP_CTRL_1, 0x8080, mute ? 0x8080 : 0x0000);
}

// Headphone power-up/-down. Mirrors the DAPM end-state of rt5682s.c for the
// "AIF1 Playback -> DAC1 -> HP Amp -> HPOL/HPOR" path with MCLK = 19.2 MHz:
// PLLB produces 24.576 MHz (48 kHz x 512), SYSCLK = PLL2.
bool RedrixSOFAudioDevice::rt5682sHeadphonePower(bool on) {
    if (!i2cBase) return false;

    if (on) {
        // ---- PLLB: 19.2 MHz -> 24.576 MHz  (pllb_table {19200000,24576000,2,6,3})
        rt5682sUpdateBits(RT5682S_REG_GLB_CLK, 0x0300, 0x0000);          // PLL_SRC = MCLK
        rt5682sUpdateBits(RT5682S_REG_PLL_CTRL_3, 0x03FF, 6);            // PLLB_N = 6
        rt5682sUpdateBits(RT5682S_REG_PLL_CTRL_4, 0x1F1F, (2 << 8) | 3); // PLLB_M = 2, K = 3
        rt5682sUpdateBits(RT5682S_REG_PLL_CTRL_6, 0x3C00, 0x0000);       // sel_ps|byp_ps|m_bp|k_bp = 0
        rt5682sUpdateBits(RT5682S_REG_PLL_CTRL_7, 0x0001, 0x0001);       // PLLB_SRC = DFIN
        // rt5682s_set_pllb_power(1)
        rt5682sUpdateBits(RT5682S_REG_PWR_ANLG_3, 0x4000 | 0x1000 | 0x0020,
                                                    0x4000 | 0x1000 | 0x0020); // LDO/BIAS/PWR_PLLB
        rt5682sUpdateBits(RT5682S_REG_PWR_ANLG_3, 0x0080, 0x0080);             // RSTB_PLLB
        IOSleep(1);

        // ---- SYSCLK = PLL2, I2S master clock source = PLL2
        rt5682sUpdateBits(RT5682S_REG_GLB_CLK, 0xE000, 0x4000);       // SCLK_SRC = PLL2 (2 << 13)
        rt5682sUpdateBits(RT5682S_REG_ADDA_CLK_1, 0x0070, 0x0020);    // I2S_M_CLK_SRC = PLL2
        rt5682sUpdateBits(RT5682S_REG_I2S2_M_CLK_CTRL_1, 0x0070, 0x0020);

        // ---- set_filter_clk(): FILTER_CLK_DIV + ADC/DAC OSR for 24.576 MHz
        rt5682sUpdateBits(RT5682S_REG_PWR_DIG_2, 0x0F00, 10 << 8);    // FILTER_CLK_DIV
        rt5682sUpdateBits(RT5682S_REG_ADDA_CLK_1, 0xF000, 1 << 12);   // ADC_OSR
        rt5682sUpdateBits(RT5682S_REG_ADDA_CLK_1, 0x000F, 1 << 0);    // DAC_OSR

        // ---- supplies / power
        rt5682sUpdateBits(RT5682S_REG_PWR_ANLG_3, 0x0100 | 0x0002 | 0x0004,
                                                  0x0100 | 0x0002 | 0x0004); // LDO|LDO_MB1|LDO_MB2
        rt5682sUpdateBits(RT5682S_REG_PWR_ANLG_2, 0x8000, 0x8000);    // MCLK0 detect power
        rt5682sUpdateBits(RT5682S_REG_CLK_DET, 0x8000, 0x8000);       // SYS_CLK_DET
        rt5682sUpdateBits(RT5682S_REG_PWR_DIG_1, 0x8000, 0x8000);     // PWR_I2S1
        rt5682sUpdateBits(RT5682S_REG_PWR_DIG_2, 0x0400, 0x0400);     // DAC Stereo1 filter
        rt5682sUpdateBits(RT5682S_REG_PWR_DIG_1, 0x0800 | 0x0400,
                                                  0x0800 | 0x0400);  // DAC L1 | DAC R1

        // ---- HP amp: rt5682s_hp_amp_event(POST_PMU)
        rt5682sUpdateBits(RT5682S_REG_DEPOP_1, 0x0060, 0x0060);       // OUT_HP_L_EN | OUT_HP_R_EN
        IOSleep(15);
        rt5682sUpdateBits(RT5682S_REG_DEPOP_1, 0x001B, 0x001B);       // LDO_PUMP|PUMP|CAPLESS L/R
        i2cWrite16(RT5682S_REG_BIAS_CUR_CTRL_11, 0x6666);
        i2cWrite16(RT5682S_REG_BIAS_CUR_CTRL_12, 0xA82A);
        rt5682sUpdateBits(RT5682S_REG_HP_CTRL_2, 0x6001, 0x6001);     // HPO L/R path + ip en gating
        IOSleep(5);
        rt5682sUpdateBits(RT5682S_REG_HP_AMP_DET_CTL_1, 0x0070, 0x0050); // CP_SW_SIZE_L|S
        rt5682sMute(false);
    } else {
        rt5682sMute(true);
        rt5682sUpdateBits(RT5682S_REG_HP_CTRL_2, 0x6001, 0x0000);
        rt5682sUpdateBits(RT5682S_REG_HP_AMP_DET_CTL_1, 0x0070, 0x0020); // CP_SW_SIZE_M
        rt5682sUpdateBits(RT5682S_REG_DEPOP_1, 0x001B, 0x0000);
        rt5682sUpdateBits(RT5682S_REG_DEPOP_1, 0x0060, 0x0000);
        rt5682sUpdateBits(RT5682S_REG_PWR_DIG_1, 0x0C00 | 0x8000, 0x0000);
        rt5682sUpdateBits(RT5682S_REG_PWR_DIG_2, 0x0400, 0x0000);
        rt5682sUpdateBits(RT5682S_REG_PWR_ANLG_3, 0x4000 | 0x1000 | 0x0020 | 0x0080, 0x0000);
    }
    return true;
}

// ==================== MAX98390 speaker amps (4x) ====================
//
// Ported from sound/soc/codecs/max98390.c (max98390_i2c_probe, max98390_probe,
// max98390_init_regs, max98390_dsm_init, max98390_dai_hw_params,
// max98390_set_clock, max98390_dai_tdm_slot, max98390_dac_event) and
// sound/soc/intel/boards/sof_maxim_common.c.
//
// Linux talks to the amps in plain I2S (2ch x 32 bit, 64 BCLK/LRCLK): all
// four amps listen to SSP1 and each selects its own channel via
// PCM_CH_SRC_1.RX_CH_SRC ("Left/Right/Tweeter Left/Right DAI Sel Mux").
// The DSM bins (dsm_param_*.bin) do not exist on this board, so - exactly
// like Linux - DSM defaults are used and only the per-amp r0 / temperature
// calibration from the SSDT _DSD is written.

bool RedrixSOFAudioDevice::initMax98390() {
    if (!initI2C()) return false;

    int ok = 0;
    for (unsigned i = 0; i < REDRIX_NUM_AMPS; i++) {
        const struct RedrixAmp *amp = &redrix_amps[i];
        UInt16 a = amp->i2cAddr;

        // --- probe: revision ID (0x24FF == 0x42) ---
        UInt8 rev = 0;
        if (!max98390Read(a, MAX98390_REG_REV_ID, &rev) || rev != MAX98390_REV_ID_VALUE) {
            char d[64]; snprintf(d, sizeof(d), "0x%02x@0x%02x", rev, a);
            setProperty("MAX98390-Err", d);
            continue;
        }

        // --- software reset, then 20 ms settle (max98390_probe) ---
        max98390Write(a, MAX98390_REG_SOFTWARE_RESET, 0x01);
        IOSleep(20);

        // --- max98390_init_regs() ---
        for (unsigned r = 0; r < sizeof(max98390_init_regs) / sizeof(max98390_init_regs[0]); r++)
            max98390Write(a, max98390_init_regs[r].reg, (UInt8)max98390_init_regs[r].val);

        // voltage / current sense slot select: PCM_CH_SRC_2 = (imon << 4 | vmon)
        max98390Write(a, MAX98390_REG_PCM_CH_SRC_2,
                      (UInt8)((amp->imonSlot << 4) | amp->vmonSlot));
        // TX Hi-Z = 0 and TX enable = 1 for both sense slots
        for (int s = 0; s < 2; s++) {
            UInt8 slot = (s == 0) ? amp->vmonSlot : amp->imonSlot;
            if (slot < 8) {
                max98390UpdateBits(a, MAX98390_REG_PCM_TX_HIZ_CTRL_A, (UInt8)(1 << slot), 0);
                max98390UpdateBits(a, MAX98390_REG_PCM_TX_EN_A,
                                   (UInt8)(1 << slot), (UInt8)(1 << slot));
            } else {
                max98390UpdateBits(a, MAX98390_REG_PCM_TX_HIZ_CTRL_B, (UInt8)(1 << (slot - 8)), 0);
                max98390UpdateBits(a, MAX98390_REG_PCM_TX_EN_B,
                                   (UInt8)(1 << (slot - 8)), (UInt8)(1 << (slot - 8)));
            }
        }

        // --- DSM calibration from the _DSD (max98390_probe) ---
        max98390Write(a, MAX98390_REG_RECIP_RDC_ROOM_BYTE0, (UInt8)(amp->r0Calib & 0xFF));
        max98390Write(a, MAX98390_REG_RECIP_RDC_ROOM_BYTE1, (UInt8)((amp->r0Calib >> 8) & 0xFF));
        max98390Write(a, MAX98390_REG_RECIP_RDC_ROOM_BYTE2, (UInt8)((amp->r0Calib >> 16) & 0xFF));
        max98390Write(a, MAX98390_REG_ROOM_TEMPERATURE_BYTE1, (UInt8)((amp->tempCalib >> 8) & 0xFF));
        max98390Write(a, MAX98390_REG_ROOM_TEMPERATURE_BYTE0, (UInt8)(amp->tempCalib & 0xFF));

        // --- TDM: 4 slots x 32 bit, 48 kHz (max98390_dai_tdm_slot + set_clock) ---
        max98390UpdateBits(a, MAX98390_REG_PCM_MODE_CFG, (UInt8)MAX98390_CHANSZ_MASK,
                           (UInt8)MAX98390_CHANSZ_32);
        max98390UpdateBits(a, MAX98390_REG_PCM_SR_SETUP, (UInt8)MAX98390_SR_MASK,
                           (UInt8)MAX98390_SR_48000);
        max98390UpdateBits(a, MAX98390_REG_PCM_CLK_SETUP, (UInt8)MAX98390_BSEL_MASK,
                           (UInt8)MAX98390_BSEL_128BCLK);
        // --- max98390_dai_set_fmt(): link is DSP_B + codec consumer (CBC_CFC) ---
        // FORMAT = TDM_MODE0; the reset default is FORMAT 0 (I2S), which decodes
        // nothing from the SSP1 DSP_B 4-slot TDM stream -> no sound (the
        // max98390_dai_set_fmt() port was missing).  BCLK edge stays normal
        // (NB_NF, bit 2 = 0), PCM_MASTER_MODE = slave (was already 0 at reset).
        max98390UpdateBits(a, MAX98390_REG_PCM_MODE_CFG, (UInt8)MAX98390_FORMAT_MASK,
                           (UInt8)MAX98390_FORMAT_TDM_MODE0);
        max98390UpdateBits(a, MAX98390_REG_PCM_MASTER_MODE, (UInt8)MAX98390_MASTER_MODE_MASK,
                           (UInt8)MAX98390_MASTER_MODE_SLAVE);
        // RX slots: every amp receives slots 0+1 (rx_mask 0x3)
        max98390UpdateBits(a, MAX98390_REG_PCM_RX_EN_A, 0xFF, (UInt8)MAX98390_TDM_RX_MASK);
        max98390UpdateBits(a, MAX98390_REG_PCM_RX_EN_B, 0xFF, 0x00);
        // TX (V/I sense) slots: TX Hi-Z = ~tx_mask, one own slot per amp
        max98390UpdateBits(a, MAX98390_REG_PCM_TX_HIZ_CTRL_A, 0xFF,
                           (UInt8)(~amp->txSlotMask & 0xFF));
        max98390UpdateBits(a, MAX98390_REG_PCM_TX_HIZ_CTRL_B, 0xFF, 0x00);
        // channel select ("DAI Sel Mux": Left for the L amps, Right for the R amps)
        max98390UpdateBits(a, MAX98390_REG_PCM_CH_SRC_1, 0x03, amp->rxChSrc);

        ok++;
    }

    { char d[48]; snprintf(d, sizeof(d), "%d/%d amps", ok, (int)REDRIX_NUM_AMPS);
      setProperty("MAX98390", d); }
    max98390MuteState = false;
    return ok > 0;
}

// Playback enable/disable (max98390_dac_event POST_PMU / POST_PMD)
void RedrixSOFAudioDevice::max98390Enable(bool on) {
    if (!i2cBase) return;
    for (unsigned i = 0; i < REDRIX_NUM_AMPS; i++) {
        UInt16 a = redrix_amps[i].i2cAddr;
        if (on) {
            max98390UpdateBits(a, MAX98390_REG_AMP_EN,    MAX98390_AMP_EN_MASK, 1);
            max98390UpdateBits(a, MAX98390_REG_GLOBAL_EN, MAX98390_GLOBAL_EN_MASK, 1);
        } else {
            max98390UpdateBits(a, MAX98390_REG_GLOBAL_EN, MAX98390_GLOBAL_EN_MASK, 0);
            max98390UpdateBits(a, MAX98390_REG_AMP_EN,    MAX98390_AMP_EN_MASK, 0);
        }
    }
}

// Cheap digital mute for the sleep / clamshell window: DSM_VOL_CTRL = 0
// (-80 dB) instead of a full power down, so DMA/DSP state is untouched.
void RedrixSOFAudioDevice::max98390SetMute(bool mute) {
    if (!i2cBase) return;
    if (max98390MuteState == mute) return;
    for (unsigned i = 0; i < REDRIX_NUM_AMPS; i++)
        max98390Write(redrix_amps[i].i2cAddr, MAX98390_REG_DSM_VOL_CTRL, mute ? 0x00 : 0xA0);
    max98390MuteState = mute;
}


// ==================== Bring-up milestone markers ====================
// The service instance is destroyed when start() returns false, taking its
// properties with it. Milestones are therefore also stored on the provider
// (IOPCIDevice) so `ioreg -l -n HDAS@1F,3` shows how far initDSP() got.
void RedrixSOFAudioDevice::stage(const char *msg) {
    if (!pciDevice) return;
    pciDevice->setProperty("Redrix-Stage", msg);
    // Rolling history so a failure at the end does not hide the earlier steps.
    size_t len = strlen(stageTrace);
    if (len + 2 < sizeof(stageTrace)) {
        snprintf(stageTrace + len, sizeof(stageTrace) - len, "%s%s",
                 len ? " | " : "", msg);
        pciDevice->setProperty("Redrix-Trace", stageTrace);
    }
    IOLog("RedrixSOF: %s\n", msg);
}

void RedrixSOFAudioDevice::stagef(const char *fmt, ...) {
    char buf[192];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    stage(buf);
}

// ==================== DSP Init (called from start and wake) ====================

bool RedrixSOFAudioDevice::initDSP() {
    volatile UInt8 *hda = hdaBase;
    volatile UInt8 *dsp = dspBase;
    if (!hda || !dsp) return false;
    stage("dsp: enter");

    {
        UInt64 dspLen = dspBarMap->getLength();
        UInt16 gcap = rd16(hda, HDA_GCAP);
        int numISS = (gcap >> 8) & 0xF;
        int numOSS = (gcap >> 12) & 0xF;
        { char d[64]; snprintf(d, sizeof(d), "GCAP=0x%04x ISS=%d OSS=%d sIdx=%d",
              gcap, numISS, numOSS, numISS);
          setProperty("HDA-Streams", d); }
        int sIdx = numISS; // first output stream
        UInt32 sTag = 1;
        UInt32 sd = SD_BASE + (UInt32)sIdx * SD_SIZE;
        UInt32 ppCap = 0, spibCap = 0;
        UInt32 fwSize = (UInt32)sof_fw_size;
        UInt32 payloadOffset = 0, payloadSize = 0;
        IOBufferMemoryDescriptor *fwBuf = nullptr, *bdlBuf = nullptr;
        UInt32 numBdl = 0;
        bool fwLoaded = false;

        // EM2: set bit 14 to match Linux
        wr32(hda, HDA_VS_EM2, rd32(hda, HDA_VS_EM2) | 0x4000);
        IODelay(100);
        stagef("dsp: em2 done");

        // ==================== HDA CONTROLLER INIT (match Linux hda_dsp_ctrl_init_chip) =========
        // Disable misc clock gating during init (PCI CGCTL bit 6)
        { UInt8 cgctl = pciDevice->configRead8(0x48);
          pciDevice->configWrite8(0x48, cgctl & ~(1U << 6)); }

        // Clear WAKESTS if controller not in reset
        if (rd32(hda, HDA_GCTL) & 1)
            wr32(hda, 0x0E, 0xFFFF);  // WAKESTS = SOF_HDA_WAKESTS_INT_MASK

        // ==================== GCTL RESET ====================
        // Do this BEFORE FW loading so decouple FIFO is allocated from the start
        wr32(hda, HDA_GCTL, rd32(hda, HDA_GCTL) & ~1U); // enter reset
        for (int t = 0; t < 100; t++) { if (!(rd32(hda, HDA_GCTL) & 1)) break; IODelay(1000); }
        IODelay(1000);

        // NOTE: ppCap is not yet discovered (done at line ~432), so PPCTL
        // is set later at line ~438 after the capability walk.

        // Exit reset
        wr32(hda, HDA_GCTL, rd32(hda, HDA_GCTL) | 1U);
        for (int t = 0; t < 100; t++) { if (rd32(hda, HDA_GCTL) & 1) break; IODelay(1000); }
        stagef("dsp: gctl=0x%x gcap=0x%04x", rd32(hda, HDA_GCTL), rd16(hda, HDA_GCAP));
        IODelay(1500);
        wr32(hda, HDA_GCTL, rd32(hda, HDA_GCTL) | (1U << 8)); // Accept Unsol

        // Post-reset HDA init (Linux hda_dsp_ctrl_init_chip lines 225-256)
        { UInt32 hdaLen = (UInt32)(dspBarMap ? hdaBarMap->getLength() : 0x4000);
          // Clear stream status for ALL streams (not just loader)
          UInt16 gcap = rd16(hda, 0x00);
          int iss = (gcap >> 8) & 0x0F;
          int oss = (gcap >> 12) & 0x0F;
          for (int i = 0; i < iss + oss; i++) {
              UInt32 sdOff = SD_BASE + (UInt32)i * SD_SIZE;
              wr32(hda, sdOff + SD_REG_STS, 0x1C);  // clear status bits
          }
          // Clear WAKESTS
          wr32(hda, 0x0E, 0xFFFF);
          // Clear INTSTS (write 1 to clear)
          wr32(hda, 0x24, 0xC0000000 | ((1U << (iss + oss)) - 1));
          // Enable INTCTL (GIE + CIE)
          wr32(hda, HDA_INTCTL, (1U << 31) | (1U << 30));
        }

        // Re-enable misc clock gating (PCI CGCTL bit 6)
        { UInt8 cgctl = pciDevice->configRead8(0x48);
          pciDevice->configWrite8(0x48, cgctl | (1U << 6)); }
        stage("dsp: hda reset ok");

        // ==================== FIRMWARE LOADING ====================

        UInt32 extSig = *(UInt32 *)sof_fw_data;
        if (extSig == 0x6e614d58) // 'XMan'
            payloadOffset = *(UInt32 *)(sof_fw_data + 4);
        payloadSize = fwSize - payloadOffset;

        if (payloadOffset >= fwSize || payloadSize == 0) {
            setProperty("Status", "FAILED: bad FW payload");
            stage("dsp: FAILED bad fw payload");
            goto done;
        }
        stage("dsp: fw payload ok");

        // DSP reset + power up (host-managed cores only — core 0 on ADL, see
        // ADSP_HOST_CORES; Linux hda_dsp_core_power_up masks with
        // chip->host_managed_cores_mask)
        wr32(dsp, DSP_ADSPCS, rd32(dsp, DSP_ADSPCS) | ADSPCS_CRST(ADSP_HOST_CORES) | ADSPCS_CSTALL(ADSP_HOST_CORES));
        IODelay(1000);
        wr32(dsp, DSP_ADSPCS, rd32(dsp, DSP_ADSPCS) | ADSPCS_SPA(ADSP_HOST_CORES));
        if (!poll32(dsp, DSP_ADSPCS, ADSPCS_CPA(ADSP_HOST_CORES), ADSPCS_CPA(ADSP_HOST_CORES), 50000)) {
            setProperty("Status", "FAILED: core power");
            { char b[80]; snprintf(b, sizeof(b), "dsp: FAILED core power adspcs=0x%x",
                  rd32(dsp, DSP_ADSPCS)); stage(b); }
            goto done;
        }
        stagef("dsp: core power ok adspcs=0x%x", rd32(dsp, DSP_ADSPCS));

        // Allocate FW DMA buffers
        fwBuf = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,
            kIOMemoryPhysicallyContiguous | kIODirectionInOut, payloadSize, 0xFFFFFFFFFFFFF000ULL);
        if (!fwBuf) { setProperty("Status", "FAILED: FW alloc"); goto done; }
        fwBuf->prepare();
        memcpy(fwBuf->getBytesNoCopy(), sof_fw_data + payloadOffset, payloadSize);

        numBdl = (payloadSize + PAGE_SIZE - 1) / PAGE_SIZE;
        if (numBdl > 256) numBdl = 256;
        {
            UInt32 bdlSize = ((numBdl * 16) + 127) & ~127U;
            bdlBuf = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,
                kIOMemoryPhysicallyContiguous | kIODirectionInOut, bdlSize, 0xFFFFFFFFFFFFFF80ULL);
            if (!bdlBuf) { fwBuf->complete(); fwBuf->release(); fwBuf = nullptr;
                           setProperty("Status", "FAILED: BDL alloc"); goto done; }
            bdlBuf->prepare();
            HdaBdlEntry *bdl = (HdaBdlEntry *)bdlBuf->getBytesNoCopy();
            memset(bdl, 0, bdlSize);
            UInt32 rem = payloadSize; IOByteCount boff = 0;
            for (UInt32 i = 0; i < numBdl && rem > 0; i++) {
                IOByteCount segLen = 0;
                IOPhysicalAddress segP = fwBuf->getPhysicalSegment(boff, &segLen, 0);
                UInt32 chunk = (rem > PAGE_SIZE) ? PAGE_SIZE : rem;
                if (segLen < chunk) chunk = (UInt32)segLen;
                bdl[i].addrLow = (UInt32)(segP & 0xFFFFFFFF);
                bdl[i].addrHigh = (UInt32)(segP >> 32);
                bdl[i].size = chunk;
                bdl[i].ioc = (rem <= chunk) ? 1 : 0;
                rem -= chunk; boff += chunk;
            }
        }
        IOPhysicalAddress bdlPhys = bdlBuf->getPhysicalAddress();
        stage("dsp: fw dma ready");

        // Find PP, SPIB, and ML capabilities
        UInt32 mlCap = 0;
        {
            UInt32 hdaLen = (UInt32)hdaBarMap->getLength();
            for (UInt32 o = 0x500; o < hdaLen && o < 0x2000; o += 0x10) {
                UInt16 capId = (rd32(hda, o) >> 16) & 0xFFF;
                if (capId == HDA_CAP_ML_ID && !mlCap) mlCap = o;
                if (capId == HDA_CAP_PP_ID && !ppCap) ppCap = o;
                if (capId == HDA_CAP_SPIB_ID && !spibCap) spibCap = o;
            }
        }

        stage("dsp: caps scanned");

        // PPCTL: PIE + GPROCEN + decouple (speaker + headphone + capture)
        if (ppCap)
            wr32(hda, ppCap + PP_PPCTL, (1U << 31) | PP_PPCTL_GPROCEN | (1U << sIdx) | (1U << (sIdx + 1)) | (1U << capIdx));

        // Program code loader stream
        streamReset(hda, sd);
        wr32(hda, sd + SD_REG_BDLPL, (UInt32)(bdlPhys & 0xFFFFFFFF));
        wr32(hda, sd + SD_REG_BDLPU, (UInt32)(bdlPhys >> 32));
        wr32(hda, sd + SD_REG_CBL, payloadSize);
        wr16(hda, sd + SD_REG_LVI, (UInt16)(numBdl - 1));
        wr16(hda, sd + SD_REG_FMT, HDA_CL_STREAM_FMT);
        wr8(hda, sd + 2, (UInt8)((sTag & 0xF) << 4));

        if (spibCap) {
            wr32(hda, spibCap + 0x04, rd32(hda, spibCap + 0x04) | (1U << sIdx));
            wr32(hda, spibCap + 0x08 + (UInt32)sIdx * 0x08, payloadSize);
        }

        // Set all SSPs to clock consumer/codec provider (CBP_CFP) mode
        // Linux: hda_ssp_set_cbp_cfp() in hda-loader.c — REQUIRED before FW load!
        // SSP base = BAR4 + 0x10000, each SSP = 0x1000, SSC1 offset = 0x4
        // CBP_CFP = BIT(25) | BIT(24) = 0x03000000
        for (int s = 0; s < 3; s++) {  // CNL_SSP_COUNT = 3
            UInt32 ssc1Off = 0x10000 + s * 0x1000 + 0x4;
            wr32(dsp, ssc1Off, rd32(dsp, ssc1Off) | 0x03000000);
        }

        // ROM IPC + core run
        wr32(dsp, IPC_HIPCIDR, IPC_BUSY | ROM_IPC_CONTROL | ROM_IPC_PURGE_FW | ((sTag - 1) << 9));
        {
            UInt32 a = rd32(dsp, DSP_ADSPCS);
            a &= ~ADSPCS_CRST(1); wr32(dsp, DSP_ADSPCS, a);
            poll32(dsp, DSP_ADSPCS, ADSPCS_CRST(1), 0, 50000);
            a = rd32(dsp, DSP_ADSPCS);
            a &= ~ADSPCS_CSTALL(1); wr32(dsp, DSP_ADSPCS, a);
        }

        stage("dsp: rom ipc sent");
        if (!poll32(dsp, IPC_HIPCIDA, IPC_DONE, IPC_DONE, 500000)) {
            { char b[96]; snprintf(b, sizeof(b), "dsp: FAILED rom ipc timeout rom=0x%x ida=0x%x",
                  rd32(dsp, ROM_STATUS), rd32(dsp, IPC_HIPCIDA)); stage(b); }
            setProperty("Status", "FAILED: ROM IPC timeout"); goto cleanup;
        }
        stage("dsp: rom ipc ok");
        wr32(dsp, IPC_HIPCIDA, rd32(dsp, IPC_HIPCIDA) | IPC_DONE);

        // Linux cl_dsp_init step 5 powers down (host_managed & ~init_core_mask)
        // = 0 on ADL/TGL (both are BIT(0)) -> nothing to do; cores 1-3 are not
        // host-managed and were never touched above.

        // Enable IPC interrupts
        wr32(dsp, IPC_HIPCCTL, 0x03);
        wr32(dsp, DSP_ADSPIC, rd32(dsp, DSP_ADSPIC) | 0x01);

        // Wait INIT_DONE → Start DMA → Wait FW_ENTERED
        { bool ok = false;
          for (int t = 0; t < 300; t++) {
              if ((rd32(dsp, ROM_STATUS) & 0xFFFFFF) == FSR_INIT_DONE) { ok = true; break; }
              IOSleep(1);
          }
          if (!ok) { { char b[96]; snprintf(b, sizeof(b), "dsp: FAILED init_done timeout rom=0x%x",
                        rd32(dsp, ROM_STATUS) & 0xFFFFFF); stage(b); }
                     setProperty("Status", "FAILED: INIT_DONE timeout"); goto cleanup; }
          stage("dsp: init_done ok");
        }
        wr32(hda, HDA_INTCTL, rd32(hda, HDA_INTCTL) | (1U << 31) | (1U << 30) | (1U << sIdx));
        wr8(hda, sd + SD_REG_STS, 0x1C);
        wr8(hda, sd, rd8(hda, sd) | SD_CTL_RUN | SD_CTL_IOCE);
        IODelay(500);

        { UInt32 romSt = 0;
          for (int t = 0; t < 3000; t++) {
              romSt = rd32(dsp, ROM_STATUS) & 0xFFFFFF;
              if (romSt == FSR_FW_ENTERED) { fwLoaded = true; break; }
              IOSleep(1);
          }
          setProperty("FW-Entered", fwLoaded ? "OK" : "TIMEOUT");
          { char b[80]; snprintf(b, sizeof(b), "dsp: fw entered=%d rom=0x%x",
                (int)fwLoaded, romSt); stage(b); }
        }

        // Stop code loader DMA
        wr8(hda, sd, rd8(hda, sd) & ~(UInt8)(SD_CTL_RUN | SD_CTL_IOCE));
        wr32(hda, HDA_INTCTL, rd32(hda, HDA_INTCTL) & ~(1U << sIdx));

        if (!fwLoaded) { setProperty("Status", "FAILED: FW load"); goto cleanup; }

        // ==================== FW_READY HANDLING ====================

        { bool ready = false;
          for (int t = 0; t < 1000; t++) {
              if (rd32(dsp, IPC_HIPCTDR) & IPC_BUSY) { ready = true; break; }
              IOSleep(1);
          }
          setProperty("FW-Ready", ready ? "OK" : "TIMEOUT");
          stage(ready ? "dsp: fw ready" : "dsp: FAILED fw ready timeout");
        }

        if (dspLen >= MBOX_UPLINK + 256) {
            volatile UInt8 *mb = dsp + MBOX_UPLINK;
            UInt32 hSz = rd32(mb, 0x00);
            UInt32 hCmd = rd32(mb, 0x04);

            if (hCmd == SOF_IPC_FW_READY && hSz >= 60 && hSz <= 200) {
                // Parse version
                char ver[80];
                snprintf(ver, sizeof(ver), "%d.%d.%d-%d ABI:%d.%d.%d",
                         rd16(mb, 0x1C), rd16(mb, 0x1E), rd16(mb, 0x20), rd16(mb, 0x22),
                         (rd32(mb, 0x40) >> 24) & 0xFF, (rd32(mb, 0x40) >> 16) & 0xFF,
                         rd32(mb, 0x40) & 0xFF);
                setProperty("FW-Version", ver);

                // Parse ext_data for mailbox offsets
                UInt32 inboxOff = 0, outboxOff = 0;
                UInt32 extOff = MBOX_UPLINK + hSz;
                for (int i = 0; i < 20; i++) {
                    if (extOff + 12 > dspLen) break;
                    UInt32 eSize = rd32(dsp, extOff), eCmd = rd32(dsp, extOff + 4);
                    UInt32 eType = rd32(dsp, extOff + 8);
                    if (eCmd != SOF_IPC_FW_READY || eSize < 12 || eSize > 4096) break;
                    if (eType == SOF_IPC_EXT_WINDOW) {
                        UInt32 nw = rd32(dsp, extOff + 12);
                        for (UInt32 w = 0; w < nw && w < 8; w++) {
                            UInt32 wb = extOff + 16 + w * 24;
                            if (wb + 24 > dspLen) break;
                            UInt32 wType = rd32(dsp, wb + 4), wId = rd32(dsp, wb + 8);
                            UInt32 wOff = rd32(dsp, wb + 20);
                            if (wType == SOF_IPC_REGION_UPBOX) inboxOff = SRAM_WIN(wId) + wOff;
                            if (wType == SOF_IPC_REGION_DOWNBOX) outboxOff = SRAM_WIN(wId) + wOff;
                        }
                    }
                    extOff += eSize;
                }
                if (!inboxOff) inboxOff = 0x81000;
                // Default outbox 0x80000 is ROM status area — WRONG!
                // Linux SRAM dump shows IPC messages at 0x82000
                // CML SOF mailbox: inbox=SRAM_WIN0+0x1000, outbox=SRAM_WIN0+0x2000
                if (!outboxOff) outboxOff = 0x82000;

                // ACK FW_READY
                wr32(dsp, IPC_HIPCTDR, rd32(dsp, IPC_HIPCTDR) | IPC_BUSY);
                wr32(dsp, IPC_HIPCTDA, IPC_DONE);

                // ==================== IPC HELPER ====================
                auto sendIpc = [&](const void *msg, UInt32 msgSize) -> UInt32 {
                    volatile UInt8 *ob = dsp + outboxOff;
                    UInt8 *src = (UInt8 *)msg;
                    for (UInt32 i = 0; i < msgSize; i += 4)
                        wr32(ob, i, *(UInt32 *)(src + i));
                    wr32(dsp, IPC_HIPCIDR, IPC_BUSY);
                    if (!poll32(dsp, IPC_HIPCIDA, IPC_DONE, IPC_DONE, 500000))
                        return 0xFFFFFFFF;
                    UInt32 replyErr = rd32(ob, 8);
                    wr32(dsp, IPC_HIPCIDA, rd32(dsp, IPC_HIPCIDA) | IPC_DONE);
                    wr32(dsp, IPC_HIPCCTL, rd32(dsp, IPC_HIPCCTL) | 0x02);
                    return (replyErr != 0) ? replyErr : 0;
                };

                // Clean up FW loader state — NO GCTL reset (would break DSP DMA)
                if (spibCap) wr32(hda, spibCap + 0x04, 0);
                streamReset(hda, sd);

                // ==================== ADL topology graph ====================
                // (see PORT-PLAN.md / docs/GROUND-TRUTH.md §5 for the graph)
                int ipcOk = 0, ipcFail = 0;
                auto countIpc = [&](UInt32 r) { if (r == 0) ipcOk++; else ipcFail++; };
                auto sendStruct = [&](const void *m, UInt32 sz) { countIpc(sendIpc(m, sz)); };

                struct PipeCfg { UInt32 pipe, sched, host, buf, dai; };
                const struct PipeCfg pipeSpk  = { PIPE_SPK_ID,  PIPE_SPK_SCHED,
                                                  PIPE_SPK_HOST, PIPE_SPK_BUF,  PIPE_SPK_DAI  };
                const struct PipeCfg pipeHp   = { PIPE_HP_ID,   PIPE_HP_SCHED,
                                                  PIPE_HP_HOST,  PIPE_HP_BUF,   PIPE_HP_DAI   };
                const struct PipeCfg pipeDmic = { PIPE_DMIC_ID, PIPE_DMIC_SCHED,
                                                  PIPE_DMIC_HOST, PIPE_DMIC_BUF, PIPE_DMIC_DAI };

                // HOST -> BUF -> DAI(SSP)
                auto buildPlayback = [&](const struct PipeCfg &p, UInt32 daiIndex, UInt32 daiFmt) {
                    struct sof_ipc_pipe_new pn;
                    sof_pipe_new_init(&pn, p.sched, p.pipe, p.dai);
                    sendStruct(&pn, (UInt32)sizeof(pn));

                    struct sof_ipc_buffer b;
                    sof_buffer_new_init(&b, p.buf, p.pipe, PIPE_BUF_SIZE);
                    sendStruct(&b, (UInt32)sizeof(b));

                    struct sof_ipc_comp_host h;
                    sof_comp_host_init(&h, p.host, p.pipe, SOF_IPC_STREAM_PLAYBACK,
                                       SOF_IPC_FRAME_S16_LE);
                    sendStruct(&h, (UInt32)sizeof(h));

                    struct sof_ipc_comp_dai d;
                    sof_comp_dai_init(&d, p.dai, p.pipe, SOF_IPC_STREAM_PLAYBACK,
                                      SOF_DAI_INTEL_SSP, daiIndex, daiFmt);
                    sendStruct(&d, (UInt32)sizeof(d));

                    struct sof_ipc_pipe_comp_connect c;
                    sof_comp_connect_init(&c, p.host, p.buf);
                    sendStruct(&c, (UInt32)sizeof(c));
                    sof_comp_connect_init(&c, p.buf, p.dai);
                    sendStruct(&c, (UInt32)sizeof(c));

                    struct sof_ipc_pipe_ready r;
                    sof_pipe_ready_init(&r, p.sched);
                    sendStruct(&r, (UInt32)sizeof(r));
                };

                // DAI(DMIC) -> BUF -> HOST
                auto buildDmicCapture = [&](const struct PipeCfg &p) {
                    struct sof_ipc_pipe_new pn;
                    sof_pipe_new_init(&pn, p.sched, p.pipe, p.dai);
                    sendStruct(&pn, (UInt32)sizeof(pn));

                    struct sof_ipc_buffer b;
                    sof_buffer_new_init(&b, p.buf, p.pipe, PIPE_BUF_SIZE);
                    sendStruct(&b, (UInt32)sizeof(b));

                    struct sof_ipc_comp_dai d;
                    sof_comp_dai_init(&d, p.dai, p.pipe, SOF_IPC_STREAM_CAPTURE,
                                      SOF_DAI_INTEL_DMIC, 0, SOF_IPC_FRAME_S32_LE);
                    sendStruct(&d, (UInt32)sizeof(d));

                    struct sof_ipc_comp_host h;
                    sof_comp_host_init(&h, p.host, p.pipe, SOF_IPC_STREAM_CAPTURE,
                                       SOF_IPC_FRAME_S32_LE);
                    sendStruct(&h, (UInt32)sizeof(h));

                    struct sof_ipc_pipe_comp_connect c;
                    sof_comp_connect_init(&c, p.dai, p.buf);
                    sendStruct(&c, (UInt32)sizeof(c));
                    sof_comp_connect_init(&c, p.buf, p.host);
                    sendStruct(&c, (UInt32)sizeof(c));

                    struct sof_ipc_pipe_ready r;
                    sof_pipe_ready_init(&r, p.sched);
                    sendStruct(&r, (UInt32)sizeof(r));
                };

                buildPlayback(pipeSpk, 1 /*SSP1*/, SOF_IPC_FRAME_S32_LE);   // 4x MAX98390
                buildPlayback(pipeHp,  0 /*SSP0*/, SOF_IPC_FRAME_S24_4LE);  // RT5682S
                buildDmicCapture(pipeDmic);                                  // DMIC

                // ============ DAI_CONFIG (216 bytes, union @52, ssp 60) ============
                // SSP0 -> RT5682S : I2S, 24 bit, 2 slots, mclk 19.2M, bclk 2.4M
                { struct sof_ipc_dai_config dc;
                  sof_dai_config_ssp_init(&dc, 0, SOF_DAI_FMT_I2S | SOF_DAI_FMT_CBC_CFC);
                  dc.u.ssp.mclk_rate = SSP0_MCLK_RATE;
                  dc.u.ssp.fsync_rate = 48000;
                  dc.u.ssp.bclk_rate = SSP0_BCLK_RATE;
                  dc.u.ssp.tdm_slots = SSP0_TDM_SLOTS;
                  dc.u.ssp.rx_slots = 3;
                  dc.u.ssp.tx_slots = 3;
                  dc.u.ssp.sample_valid_bits = SSP0_VALID_BITS;
                  dc.u.ssp.tdm_slot_width = SSP0_SLOT_WIDTH;
                  dc.u.ssp.mclk_direction = 1;
                  dc.u.ssp.clks_control = SSP0_CLKS_CTRL;
                  countIpc(sendIpc(&dc, (UInt32)sizeof(dc))); }

                // SSP1 -> 4x MAX98390 : DSP_B, 32 bit, 4-slot TDM, mclk 19.2M, bclk 6.144M
                { struct sof_ipc_dai_config dc;
                  sof_dai_config_ssp_init(&dc, 1, SOF_DAI_FMT_DSP_B | SOF_DAI_FMT_CBC_CFC);
                  dc.u.ssp.mclk_rate = SSP1_MCLK_RATE;
                  dc.u.ssp.fsync_rate = 48000;
                  dc.u.ssp.bclk_rate = SSP1_BCLK_RATE;
                  dc.u.ssp.tdm_slots = SSP1_TDM_SLOTS;
                  dc.u.ssp.rx_slots = 15;      // all 4 slots (sense return)
                  dc.u.ssp.tx_slots = 3;       // slots 0+1 carry the stereo pair
                  dc.u.ssp.sample_valid_bits = SSP1_VALID_BITS;
                  dc.u.ssp.tdm_slot_width = SSP1_SLOT_WIDTH;
                  dc.u.ssp.mclk_direction = 1;
                  dc.u.ssp.clks_control = SSP1_CLKS_CTRL;
                  countIpc(sendIpc(&dc, (UInt32)sizeof(dc))); }

                // DMIC (2 PDM controllers -> 4 channels)
                { struct sof_ipc_dai_config dc;
                  sof_dai_config_dmic_init(&dc);
                  dc.u.dmic.driver_ipc_version = 1;
                  dc.u.dmic.pdmclk_min = 2400000;
                  dc.u.dmic.pdmclk_max = 4800000;
                  dc.u.dmic.fifo_fs = 48000;
                  dc.u.dmic.fifo_bits = 32;
                  dc.u.dmic.fifo_bits_b = 32;
                  dc.u.dmic.duty_min = 40;
                  dc.u.dmic.duty_max = 60;
                  dc.u.dmic.num_pdm_active = 2;
                  dc.u.dmic.wake_up_time = 400;
                  dc.u.dmic.pdm[0].id = 0;
                  dc.u.dmic.pdm[0].enable_mic_a = 1;
                  dc.u.dmic.pdm[0].enable_mic_b = 1;
                  dc.u.dmic.pdm[1].id = 1;
                  dc.u.dmic.pdm[1].enable_mic_a = 1;
                  dc.u.dmic.pdm[1].enable_mic_b = 1;
                  countIpc(sendIpc(&dc, (UInt32)sizeof(dc))); }

                { char r[32]; snprintf(r, sizeof(r), "%d OK, %d FAIL", ipcOk, ipcFail);
                  setProperty("Topology", r); stage(r); }
                stage("dsp: topology sent");


                // PM_CTX_RESTORE — Linux sends this between PIPE_COMPLETE and PCM_PARAMS
                // Clears pm_prepare_D3 flag in firmware (required for IPC processing)
                { UInt32 pm[3] = {12, 0x40020000, 0};
                  UInt32 pmr = sendIpc(pm, 12);
                  char pmstr[32]; snprintf(pmstr, sizeof(pmstr), "PM_RESTORE=%u", pmr);
                  setProperty("PM", pmstr); stage(pmstr);
                }

                // Save hardware state
                hdaBase = hda; dspBase = dsp;
                this->ppCap = ppCap; this->spibCap = spibCap; this->mlCap = mlCap;
                this->sIdx = sIdx; this->sTag = sTag; this->sd = sd;
                this->capIdx = 0; this->capTag = 1;
                this->capSd = SD_BASE;
                this->outboxOff = outboxOff;
                hwReady = true; isPlaying = false; isCapturing = false; activePlaybackHost = PIPE_SPK_HOST;

                // Allocate DMA buffers (same as before)
                if (!sharedDmaBuf) {
                    // Audio buffer MUST be below 4GB — compressed page table uses 20-bit PFN
                    sharedDmaBuf = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
                        kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut,
                        kRedrixSOF_BufferSize, 0x00000000FFFFF000ULL);
                    if (sharedDmaBuf) sharedDmaBuf->prepare();
                }
                if (sharedDmaBuf) bzero(sharedDmaBuf->getBytesNoCopy(), kRedrixSOF_BufferSize);
                if (!sharedBdlBuf) {
                    UInt32 numBdl = (kRedrixSOF_BufferSize + PAGE_SIZE - 1) / PAGE_SIZE;
                    UInt32 bdlSz = ((numBdl * 16) + 127) & ~127U;
                    sharedBdlBuf = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,
                        kIOMemoryPhysicallyContiguous | kIODirectionInOut, bdlSz, 0xFFFFFFFFFFFFFF80ULL);
                    if (sharedBdlBuf && sharedDmaBuf) {
                        sharedBdlBuf->prepare();
                        HdaBdlEntry *abdl = (HdaBdlEntry *)sharedBdlBuf->getBytesNoCopy();
                        memset(abdl, 0, bdlSz);
                        UInt64 phys = sharedDmaBuf->getPhysicalAddress();
                        UInt32 rem = kRedrixSOF_BufferSize;
                        for (UInt32 i = 0; i < numBdl && rem > 0; i++) {
                            UInt32 chunk = (rem > PAGE_SIZE) ? PAGE_SIZE : rem;
                            abdl[i].addrLow = (UInt32)(phys & 0xFFFFFFFF);
                            abdl[i].addrHigh = (UInt32)(phys >> 32);
                            abdl[i].size = chunk; abdl[i].ioc = 1;
                            rem -= chunk; phys += chunk;
                        }
                    }
                }
                if (!capDmaBuf) {
                    capDmaBuf = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
                        kernel_task, kIOMemoryPhysicallyContiguous | kIODirectionInOut,
                        kRedrixSOF_CapBufferSize, 0xFFFFFFFFFFFFF000ULL);
                    if (capDmaBuf) capDmaBuf->prepare();
                }
                if (capDmaBuf) bzero(capDmaBuf->getBytesNoCopy(), kRedrixSOF_CapBufferSize);
                if (!capBdlBuf) {
                    UInt32 numBdl = (kRedrixSOF_CapBufferSize + PAGE_SIZE - 1) / PAGE_SIZE;
                    UInt32 bdlSz = ((numBdl * 16) + 127) & ~127U;
                    capBdlBuf = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,
                        kIOMemoryPhysicallyContiguous | kIODirectionInOut, bdlSz, 0xFFFFFFFFFFFFFF80ULL);
                    if (capBdlBuf && capDmaBuf) {
                        capBdlBuf->prepare();
                        HdaBdlEntry *cbdl = (HdaBdlEntry *)capBdlBuf->getBytesNoCopy();
                        memset(cbdl, 0, bdlSz);
                        UInt64 cphys = capDmaBuf->getPhysicalAddress();
                        UInt32 crem = kRedrixSOF_CapBufferSize;
                        for (UInt32 i = 0; i < numBdl && crem > 0; i++) {
                            UInt32 chunk = (crem > PAGE_SIZE) ? PAGE_SIZE : crem;
                            cbdl[i].addrLow = (UInt32)(cphys & 0xFFFFFFFF);
                            cbdl[i].addrHigh = (UInt32)(cphys >> 32);
                            cbdl[i].size = chunk; cbdl[i].ioc = 1;
                            crem -= chunk; cphys += chunk;
                        }
                    }
                }

                // Initialize the codecs AFTER all pipelines: the SSP0/SSP1
                // DAI_CONFIG messages above are what make the DSP drive MCLK.
                // (the C1030 needed a GPIO pad hack for the passive MAX98357A; the
                //  MAX98390 amps on Redrix are configured over I2C instead.)
                initRT5682S();
                rt5682sHeadphonePower(false);     // start with the HP amp muted/off
                initMax98390();
                stage("dsp: codecs done");

                // PCM_PARAMS will be sent in startPlayback() — NOT here.
                // Sending it twice causes firmware to reject the second one.
                setProperty("Status", "Ready for UserClient");
                stage("dsp: ready for userclient");

            done_inner: ;
            } else {
                { char b[96]; snprintf(b, sizeof(b), "dsp: uplink not FW_READY sz=%u cmd=0x%08x",
                      hSz, hCmd); stage(b); }
                wr32(dsp, IPC_HIPCTDR, rd32(dsp, IPC_HIPCTDR) | IPC_BUSY);
                wr32(dsp, IPC_HIPCTDA, IPC_DONE);
            }
        }

        setProperty("Status", "OK");

    cleanup:
        if (spibCap) wr32(hda, spibCap + 0x04, rd32(hda, spibCap + 0x04) & ~(1U << sIdx));
        wr32(hda, sd + SD_REG_BDLPL, 0); wr32(hda, sd + SD_REG_BDLPU, 0);
        wr32(hda, sd + SD_REG_CBL, 0); wr16(hda, sd + SD_REG_LVI, 0);
        if (bdlBuf) { bdlBuf->complete(); bdlBuf->release(); }
        if (fwBuf) { fwBuf->complete(); fwBuf->release(); }
    }

done:
    stage(hwReady ? "dsp: exit ready" : "dsp: exit NOT ready");
    return hwReady;
}

// ==================== Power Management ====================

// Fast mute: cheap, idempotent. Two layers — codec mute (headphone only)
// and DMA-buffer bzero.
//
// Why we don't hard-stop DMA here:
//   Hard-stopping the stream (`wr8(sd, ~SD_CTL_RUN)`) makes silence air-tight
//   against coreaudiod's WriteMix re-filling the buffer, but has an
//   unacceptable side effect: with DMA stopped, the CoreAudio HAL detects a
//   dead stream and calls StopIO→StartIO, which tears down and rebuilds the
//   SOF pipeline. PCM_PARAMS IPC then times out (the abrupt DMA halt leaves
//   DSP state inconsistent), error recovery tries initDSP(), and DSP core
//   power-up fails too ("FAILED: core power") — leaving the kext unusable
//   until reboot.
//
// Keeping only bzero + codec-mute. Trade-off: coreaudiod may still fill
// the ring once or twice after fastMute() before it's throttled, so a
// very short loop-tone (a few hundred ms) can be audible on short
// clamshell. Acceptable — no deadlocks, no FAILED state, and on actual
// system sleep shutdownDSPGated() does a proper graceful teardown.
void RedrixSOFAudioDevice::fastMute() {
    if (i2cBase && isPlaying) {
        if (activePlaybackHost == PIPE_HP_HOST)
            rt5682sMute(true);            // HP_CTRL_1 = 0x8080
        else if (activePlaybackHost == PIPE_SPK_HOST)
            max98390SetMute(true);        // DSM_VOL_CTRL = 0 (-80 dB)
    }
    if (sharedDmaBuf) {
        bzero(sharedDmaBuf->getBytesNoCopy(), kRedrixSOF_BufferSize);
    }
}

// Short-clamshell path: lid closes but system never reaches system sleep.
// coreaudiod gets throttled, stops filling the DMA ring, hardware keeps
// looping the tail — this is the "loop-tone" symptom. fastMute stops DMA;
// on open we restart it without re-initialising the DSP pipeline. isPlaying
// is *not* cleared, so CoreAudio's HAL doesn't know we paused and resumes
// seamlessly once DMA runs again.
// The clamshell handler no longer touches audio hardware. It only toggles a
// one-byte flag in the shared flags page. The plugin reads this flag on every
// DoIOOperation(WriteMix) cycle and, if set, bzero's its just-written output
// region — digital silence at the source, with zero risk to DMA/DSP state
// (unlike a hardware SD_CTL.RUN clear, which crashed the DSP via the HAL's
// StopIO/StartIO/PCM_PARAMS storm).
void RedrixSOFAudioDevice::handleClamshellChangeGated(bool closed) {
    if (flagsBuf) {
        uint8_t *f = (uint8_t *)flagsBuf->getBytesNoCopy();
        f[kRedrixSOF_FlagOff_ClamshellMuted] = closed ? 1 : 0;
    }
    // Pop-click suppression on top of the digital silence above:
    //  - headphone: RT5682S HP_CTRL_1 L/R mute bits
    //  - speaker  : MAX98390 DSM_VOL_CTRL soft mute
    if (isPlaying && i2cBase) {
        if (activePlaybackHost == PIPE_HP_HOST)
            rt5682sMute(closed);
        else if (activePlaybackHost == PIPE_SPK_HOST)
            max98390SetMute(closed);
    }
}

IOReturn RedrixSOFAudioDevice::s_handleClamshellChange(OSObject *o, void *closedArg, void *, void *, void *) {
    bool closed = ((uintptr_t)closedArg & 0x1) != 0;
    static_cast<RedrixSOFAudioDevice *>(o)->handleClamshellChangeGated(closed);
    return kIOReturnSuccess;
}

void RedrixSOFAudioDevice::shutdownDSPGated() {
    if (!hdaBase || !dspBase) return;

    // Silence first, teardown second — prevents the DMA-ring-loop artefact.
    fastMute();

    // Stop playback if running (already on workloop, call gated form directly).
    if (isPlaying) stopPlaybackGated();

    // Disable IPC interrupts
    wr32(dspBase, IPC_HIPCCTL, 0);
    wr32(dspBase, DSP_ADSPIC, 0);

    // Power down DSP cores: stall + reset + remove power (host-managed cores
    // only — core 0 on ADL, see ADSP_HOST_CORES)
    { UInt32 a = rd32(dspBase, DSP_ADSPCS);
      a |= ADSPCS_CRST(ADSP_HOST_CORES) | ADSPCS_CSTALL(ADSP_HOST_CORES);
      a &= ~ADSPCS_SPA(ADSP_HOST_CORES);
      wr32(dspBase, DSP_ADSPCS, a);
    }
    poll32(dspBase, DSP_ADSPCS, ADSPCS_CPA(ADSP_HOST_CORES), 0, 50000);

    // Disable PPCTL
    if (ppCap) wr32(hdaBase, ppCap + PP_PPCTL, 0);

    // Stop all streams, clear INTCTL
    wr32(hdaBase, HDA_INTCTL, 0);

    // Assert HDA controller link reset
    wr32(hdaBase, HDA_GCTL, rd32(hdaBase, HDA_GCTL) & ~1U);
    for (int t = 0; t < 100; t++) { if (!(rd32(hdaBase, HDA_GCTL) & 1)) break; IODelay(1000); }

    hwReady = false;
}

// Fast, MMIO-poll-free sleep teardown. See header for rationale.
void RedrixSOFAudioDevice::shutdownForSleepGated() {
    // fastMute already guards sharedDmaBuf/i2cBase, safe if not alloc'd.
    fastMute();
    // State reset only. PCI D3 (driven by IOKit PM after we return) powers
    // down DSP + HDA. Wake calls initDSP() to fully rebuild — any IPC or
    // HDA-reset polls we did here would be thrown away on wake anyway.
    hwReady = false;
    isPlaying = false;
    isCapturing = false;
}

IOReturn RedrixSOFAudioDevice::setPowerStateGated(unsigned long powerStateOrdinal) {
    if (powerStateOrdinal == 0) {
        // Sleep — use the fast path to prevent MMIO hang-on-sleep.
        shutdownForSleepGated();
    } else {
        // Wake — full re-init (skip if already running, e.g. initial PM registration)
        if (!hwReady && pciDevice && hdaBase && dspBase) {
            // PCI power cycle
            pciDevice->setBusMasterEnable(true);
            pciDevice->setMemoryEnable(true);
            UInt8 tcsel = pciDevice->configRead8(PCI_TCSEL);
            pciDevice->configWrite8(PCI_TCSEL, tcsel & ~0x07);

            // Full DSP re-init (FW load + pipeline + GPIO)
            initDSP();
        }
    }
    return kIOPMAckImplied;
}

IOReturn RedrixSOFAudioDevice::s_setPowerState(OSObject *o, void *a0, void *, void *, void *) {
    return static_cast<RedrixSOFAudioDevice *>(o)->setPowerStateGated((unsigned long)(uintptr_t)a0);
}

IOReturn RedrixSOFAudioDevice::setPowerState(unsigned long powerStateOrdinal, IOService *whatDevice) {
    if (!commandGate) return setPowerStateGated(powerStateOrdinal);
    return commandGate->runAction(&s_setPowerState, (void *)(uintptr_t)powerStateOrdinal);
}

// System-wide power messages arrive BEFORE setPowerState — use the WillSleep
// hook to pre-mute while userspace is still alive, minimising the audible
// DMA-loop window.
void RedrixSOFAudioDevice::handleWillSleepGated() {
    fastMute();
}
IOReturn RedrixSOFAudioDevice::s_handleWillSleep(OSObject *o, void *, void *, void *, void *) {
    static_cast<RedrixSOFAudioDevice *>(o)->handleWillSleepGated();
    return kIOReturnSuccess;
}

// System-wide power event handler, registered via
//   rootDomain->registerInterest(gIOGeneralInterest, ...).
// This path — NOT message()/registerInterestedDriver — is the one that
// delivers kIOMessageSystemWillSleep and kIOPMMessageClamshellStateChange.
// Returning kIOReturnSuccess is required for WillSleep (otherwise PM waits
// its full timeout before proceeding).
IOReturn RedrixSOFAudioDevice::sPowerInterestHandler(void *target, void *refCon,
    UInt32 messageType, IOService *provider, void *messageArg, vm_size_t argSize)
{
    RedrixSOFAudioDevice *self = static_cast<RedrixSOFAudioDevice *>(target);
    if (!self) return kIOReturnSuccess;
    if (messageType == kIOMessageSystemWillSleep) {
        if (self->commandGate) self->commandGate->runAction(&s_handleWillSleep);
    } else if (messageType == kIOPMMessageClamshellStateChange) {
        // arg bitfield: bit 0 (kClamshellStateBit) = clamshell closed.
        if (self->commandGate) {
            self->commandGate->runAction(&s_handleClamshellChange, messageArg);
        }
    }
    return kIOReturnSuccess;
}

void RedrixSOFAudioDevice::stop(IOService *provider) {
    if (powerNotifier) {
        powerNotifier->remove();
        powerNotifier = nullptr;
    }
    rootDomain = nullptr;
    if (jackTimer) {
        jackTimer->cancelTimeout();
        if (getWorkLoop()) getWorkLoop()->removeEventSource(jackTimer);
        jackTimer->release(); jackTimer = nullptr;
    }
    PMstop();
    // PMstop already triggered setPowerState(0) → shutdownDSPGated, which
    // already stopped playback/capture. Belt-and-braces: call gated forms
    // directly (single-threaded in stop, safe without the gate).
    if (isPlaying) stopPlaybackGated();
    if (isCapturing) stopCaptureGated();
    if (commandGate) {
        if (getWorkLoop()) getWorkLoop()->removeEventSource(commandGate);
        commandGate->release();
        commandGate = nullptr;
    }
    if (sharedDmaBuf) { sharedDmaBuf->complete(); sharedDmaBuf->release(); sharedDmaBuf = nullptr; }
    if (sharedBdlBuf) { sharedBdlBuf->complete(); sharedBdlBuf->release(); sharedBdlBuf = nullptr; }
    if (capDmaBuf) { capDmaBuf->complete(); capDmaBuf->release(); capDmaBuf = nullptr; }
    if (capBdlBuf) { capBdlBuf->complete(); capBdlBuf->release(); capBdlBuf = nullptr; }
    if (flagsBuf) { flagsBuf->complete(); flagsBuf->release(); flagsBuf = nullptr; }
    if (i2cBarMap) { i2cBarMap->release(); i2cBarMap = nullptr; }
    if (i2cPciDevice) { i2cPciDevice->release(); i2cPciDevice = nullptr; }
    if (hdaBarMap) { hdaBarMap->release(); hdaBarMap = nullptr; }
    if (dspBarMap) { dspBarMap->release(); dspBarMap = nullptr; }
    if (pciDevice) { pciDevice->close(this); pciDevice->release(); pciDevice = nullptr; }
    IOService::stop(provider);
}

// ==================== Jack Detection Polling ====================

void RedrixSOFAudioDevice::jackPoll(IOTimerEventSource *sender) {
    if (!hwReady || !i2cBase) goto reschedule;
    {
        UInt16 ajd1 = i2cRead16(RT5682S_REG_AJD1_CTRL);
        // Raw polled value for diagnostics (bit 4 = JDH_RS: 1 = nothing plugged)
        { char d[16]; snprintf(d, sizeof(d), "0x%04x", ajd1); setProperty("AJD1", d); }
        bool hpIn = (ajd1 & 0x0010) == 0;   // RT5682S JDH_RS_MASK: 0 = jack inserted

        if (isPlaying && hpIn != lastJackState) {
            // jackPoll runs on the workloop, same as commandGate — so PM and
            // UserClient paths are already mutually excluded. No lock needed.
            lastJackState = hpIn;
            isPlaying = false;
            setProperty("Output", hpIn ? "Headphone" : "Speaker");
            // Inline stop: DMA stop + IPC TRIG_STOP + PCM_FREE
            wr8(hdaBase, sd, rd8(hdaBase, sd) & ~(UInt8)(SD_CTL_RUN | SD_CTL_IOCE | 0x08 | 0x10));
            auto sendIpc = [&](UInt32 cmd) {
                wr32(dspBase, IPC_HIPCIDA, rd32(dspBase, IPC_HIPCIDA) | IPC_DONE);
                wr32(dspBase, IPC_HIPCCTL, rd32(dspBase, IPC_HIPCCTL) | 0x02);
                IODelay(100);
                struct { UInt32 s,c,id; } __attribute__((packed)) m = {12, cmd, activePlaybackHost};
                volatile UInt8 *ob = dspBase + outboxOff;
                for (UInt32 i = 0; i < 12; i += 4) wr32(ob, i, *(UInt32*)((UInt8*)&m + i));
                wr32(dspBase, IPC_HIPCIDR, IPC_BUSY);
                poll32(dspBase, IPC_HIPCIDA, IPC_DONE, IPC_DONE, 500000);
                wr32(dspBase, IPC_HIPCIDA, rd32(dspBase, IPC_HIPCIDA) | IPC_DONE);
                wr32(dspBase, IPC_HIPCCTL, rd32(dspBase, IPC_HIPCCTL) | 0x02);
            };
            sendIpc(0x60050000); // TRIG_STOP
            sendIpc(0x60030000); // PCM_FREE
            // Power the previously active output down before switching:
            // headphone -> RT5682S HP amp off, speaker -> MAX98390 disable.
            if (i2cBase) {
                if (activePlaybackHost == PIPE_HP_HOST)      rt5682sHeadphonePower(false);
                else if (activePlaybackHost == PIPE_SPK_HOST) max98390Enable(false);
            }
            bzero(sharedDmaBuf->getBytesNoCopy(), kRedrixSOF_BufferSize);

            startPlaybackGated();
        }
    }
reschedule:
    if (sender) sender->setTimeoutMS(500);
}

// ==================== Playback Control (called by UserClient) ====================

IOReturn RedrixSOFAudioDevice::startPlaybackGated() {
    if (!hwReady || !sharedDmaBuf || !sharedBdlBuf) return kIOReturnNotReady;
    // Stop first if already playing (allows jack re-detection)
    if (isPlaying) stopPlaybackGated();
    if (isPlaying) return kIOReturnSuccess;

    // Match Linux: BDL entries = buffer_size / host_period_bytes = 65536/16384 = 4
    UInt32 hostPeriodBytes = 16384;
    UInt32 numBdl = kRedrixSOF_BufferSize / hostPeriodBytes;  // = 4 (matching Linux LVI=3)

    // Clean startPlayback: match Linux exactly (no LOSIDV, no ML link, no HP stream)

    // Step 1: Enable INTCTL for this stream
    wr32(hdaBase, HDA_INTCTL, rd32(hdaBase, HDA_INTCTL) | (1U << 31) | (1U << 30) | (1U << sIdx));

    // Step 1b: PPCTL per-stream decouple (Linux hda-stream.c:521-523)
    // Must be set BEFORE stream setup to ensure DSP gateway is active
    if (ppCap) {
        wr32(hdaBase, ppCap + PP_PPCTL,
             rd32(hdaBase, ppCap + PP_PPCTL) | (1U << sIdx));
    }

    // Step 2: Stream reset (Linux does double reset)
    streamReset(hdaBase, sd);

    // Step 2b: Second reset (Linux hda-stream.c:568-591)
    streamReset(hdaBase, sd);

    // Step 2c: Rebuild BDL with period-sized entries (4 × 16KB, matching Linux)
    { HdaBdlEntry *bdl = (HdaBdlEntry *)sharedBdlBuf->getBytesNoCopy();
      memset(bdl, 0, sharedBdlBuf->getLength());
      UInt64 phys = sharedDmaBuf->getPhysicalAddress();
      for (UInt32 i = 0; i < numBdl; i++) {
          bdl[i].addrLow  = (UInt32)((phys + i * hostPeriodBytes) & 0xFFFFFFFF);
          bdl[i].addrHigh = (UInt32)((phys + i * hostPeriodBytes) >> 32);
          bdl[i].size = hostPeriodBytes;
          bdl[i].ioc  = 1;
      }
    }
    UInt64 bdlPhys = sharedBdlBuf->getPhysicalAddress();

    // Step 2d: Program stream tag FIRST (Linux hda-stream.c:602-605)
    wr8(hdaBase, sd + 2, (UInt8)((sTag & 0xF) << 4));

    // Step 2e: Set CBL
    wr32(hdaBase, sd + SD_REG_CBL, kRedrixSOF_BufferSize);

    // Step 2f: FMT with PPCTL couple/decouple quirk (Linux hda-stream.c:624-637)
    // CML requires: couple → write FMT → decouple
    if (ppCap) {
        // Temporarily COUPLE (clear per-stream bit) before writing format
        wr32(hdaBase, ppCap + PP_PPCTL,
             rd32(hdaBase, ppCap + PP_PPCTL) & ~(1U << sIdx));
    }
    wr16(hdaBase, sd + SD_REG_FMT, 0x0011); // 48kHz, 16-bit, 2ch
    if (ppCap) {
        // Re-DECOUPLE (set per-stream bit) after writing format
        wr32(hdaBase, ppCap + PP_PPCTL,
             rd32(hdaBase, ppCap + PP_PPCTL) | (1U << sIdx));
    }

    // Step 2g: LVI, BDL address
    wr16(hdaBase, sd + SD_REG_LVI, (UInt16)(numBdl - 1));
    wr32(hdaBase, sd + SD_REG_BDLPL, (UInt32)(bdlPhys & 0xFFFFFFFF));
    wr32(hdaBase, sd + SD_REG_BDLPU, (UInt32)(bdlPhys >> 32));

    // Step 2h: Position buffer enable (Linux hda-stream.c:654-662)
    { UInt32 dplbase = rd32(hdaBase, 0x70);
      if (!(dplbase & 0x01)) {
          wr32(hdaBase, 0x74, 0);           // DPUBASE = 0
          wr32(hdaBase, 0x70, 0x00000001);  // DPLBASE: enable bit only
      }
    }

    // Step 2i: Enable stream interrupts
    wr8(hdaBase, sd, rd8(hdaBase, sd) | SD_CTL_IOCE | 0x08 | 0x10);

    // Step 3: Detect headphone jack and select the output pipeline
    // RT5682S AJD1_CTRL (0x00F0) bit 4 (JDH_RS_MASK): 0 = plugged, 1 = unplugged
    bool useHeadphone = false;
    if (i2cBase) {
        UInt16 ajd1 = i2cRead16(RT5682S_REG_AJD1_CTRL);
        useHeadphone = (ajd1 & 0x0010) == 0;  // bit 4 LOW = jack inserted
        lastJackState = useHeadphone;         // keep jackPoll in sync with our choice
        setProperty("Output", useHeadphone ? "Headphone" : "Speaker");
    }
    UInt32 activeHost = useHeadphone ? PIPE_HP_HOST : PIPE_SPK_HOST;

    // Step 4: PCM_PARAMS IPC (108-byte STREAM_PCM_PARAMS, params.hdr.size = 84)
    { struct sof_ipc_pcm_params pcm;
      sof_pcm_params_init(&pcm, activeHost, DIR_PLAYBACK, FRAME_S16,
                          (uint16_t)sTag, 2 /*channels*/, 2 /*bytes*/,
                          (uint32_t)(sharedDmaBuf->getPhysicalAddress() & 0xFFFFFFFF),
                          kRedrixSOF_BufferSize / PAGE_SIZE, kRedrixSOF_BufferSize,
                          hostPeriodBytes);
      volatile UInt8 *ob = dspBase + outboxOff;
      for (UInt32 i = 0; i < sizeof(pcm); i += 4) wr32(ob, i, *(UInt32*)((UInt8*)&pcm + i));
      wr32(dspBase, IPC_HIPCIDR, IPC_BUSY);
      if (!poll32(dspBase, IPC_HIPCIDA, IPC_DONE, IPC_DONE, 500000)) {
          setProperty("StartPlayback-Error", "PCM_PARAMS timeout");
          shutdownDSPGated(); initDSP();
          return kIOReturnTimeout;
      }
      wr32(dspBase, IPC_HIPCIDA, rd32(dspBase, IPC_HIPCIDA) | IPC_DONE);
      wr32(dspBase, IPC_HIPCCTL, rd32(dspBase, IPC_HIPCCTL) | 0x02);
    }

    // Step 5: Disable SPIB (match Linux default)
    if (spibCap) {
        wr32(hdaBase, spibCap + 0x04, rd32(hdaBase, spibCap + 0x04) & ~(1U << sIdx));
    }

    // Step 6: Start HDA DMA
    wr8(hdaBase, sd + SD_REG_STS, 0x1C);
    wr8(hdaBase, sd, rd8(hdaBase, sd) | SD_CTL_RUN | SD_CTL_IOCE | 0x08 | 0x10);
    IODelay(500);

    // Step 7: TRIG_START IPC
    wr32(dspBase, IPC_HIPCIDA, rd32(dspBase, IPC_HIPCIDA) | IPC_DONE);
    wr32(dspBase, IPC_HIPCCTL, rd32(dspBase, IPC_HIPCCTL) | 0x02);
    IODelay(100);
    { struct { UInt32 s,c,id; } __attribute__((packed)) m = {12, 0x60040000, activeHost};
      volatile UInt8 *ob = dspBase + outboxOff;
      for (UInt32 i = 0; i < 12; i += 4) wr32(ob, i, *(UInt32*)((UInt8*)&m + i));
      wr32(dspBase, IPC_HIPCIDR, IPC_BUSY);
      if (!poll32(dspBase, IPC_HIPCIDA, IPC_DONE, IPC_DONE, 500000)) {
          setProperty("StartPlayback-Error", "TRIG timeout");
          shutdownDSPGated(); initDSP();
          return kIOReturnTimeout;
      }
      wr32(dspBase, IPC_HIPCIDA, rd32(dspBase, IPC_HIPCIDA) | IPC_DONE);
      wr32(dspBase, IPC_HIPCCTL, rd32(dspBase, IPC_HIPCCTL) | 0x02);
    }

    // Step 8: power up the selected output stage
    //   headphone : RT5682S PLLB (19.2M -> 24.576M), SYSCLK=PLL2, DAC1, HP amp
    //   speaker   : MAX98390 GLOBAL_EN / AMP_EN
    if (i2cBase) {
        if (useHeadphone) {
            rt5682sHeadphonePower(true);
            rt5682sMute(false);
            UInt16 clkDet = i2cRead16(RT5682S_REG_CLK_DET);
            { char d[32]; snprintf(d, sizeof(d), "CLK=0x%04x", clkDet);
              setProperty("HP-CLK", d); }
        } else {
            max98390SetMute(false);
            max98390Enable(true);
        }
    }


    isPlaying = true;
    activePlaybackHost = activeHost;
    setProperty("Status", "Playing");
    return kIOReturnSuccess;
}

IOReturn RedrixSOFAudioDevice::stopPlaybackGated() {
    if (!isPlaying) return kIOReturnSuccess;

    // Stop DMA first
    wr8(hdaBase, sd, rd8(hdaBase, sd) & ~(UInt8)(SD_CTL_RUN | SD_CTL_IOCE | 0x08 | 0x10));

    // Helper lambda for sending IPC
    auto sendSimpleIpc = [&](UInt32 cmd) {
        wr32(dspBase, IPC_HIPCIDA, rd32(dspBase, IPC_HIPCIDA) | IPC_DONE);
        wr32(dspBase, IPC_HIPCCTL, rd32(dspBase, IPC_HIPCCTL) | 0x02);
        IODelay(100);
        struct { UInt32 s,c,id; } __attribute__((packed)) m = {12, cmd, activePlaybackHost};
        volatile UInt8 *ob = dspBase + outboxOff;
        for (UInt32 i = 0; i < 12; i += 4) wr32(ob, i, *(UInt32*)((UInt8*)&m + i));
        wr32(dspBase, IPC_HIPCIDR, IPC_BUSY);
        poll32(dspBase, IPC_HIPCIDA, IPC_DONE, IPC_DONE, 500000);
        wr32(dspBase, IPC_HIPCIDA, rd32(dspBase, IPC_HIPCIDA) | IPC_DONE);
        wr32(dspBase, IPC_HIPCCTL, rd32(dspBase, IPC_HIPCCTL) | 0x02);
    };

    sendSimpleIpc(0x60050000); // TRIG_STOP
    sendSimpleIpc(0x60030000); // PCM_FREE
    // NOTE: only send ONCE — double PCM_FREE crashes firmware (no guard like Linux ipc3-pcm.c:28)

    // Power the active output stage down again
    if (i2cBase) {
        if (activePlaybackHost == PIPE_HP_HOST) {
            rt5682sHeadphonePower(false);
        } else if (activePlaybackHost == PIPE_SPK_HOST) {
            max98390SetMute(false);       // restore the digital volume for next start
            max98390Enable(false);
        }
    }

    bzero(sharedDmaBuf->getBytesNoCopy(), kRedrixSOF_BufferSize);

    isPlaying = false;
    return kIOReturnSuccess;
}

UInt32 RedrixSOFAudioDevice::getSamplePosition() {
    if (!hwReady) return 0;
    // Use DPIB vendor-specific register (works in decouple mode, unlike LPIB)
    UInt32 dpib = rd32(hdaBase, HDA_VS_SDXDPIB_XBASE + HDA_VS_SDXDPIB_XINTERVAL * (UInt32)sIdx);
    return dpib / kRedrixSOF_BytesPerFrame;  // 4 bytes/frame (2ch S16)
}

IOReturn RedrixSOFAudioDevice::updateSPIB(UInt32 byteOffset) {
    // Keep SPIB at full buffer size so DMA loops continuously.
    // WriteMix writes data to the ring buffer; DMA reads it all.
    // Setting SPIB to a smaller value causes DMA to stall when it catches up.
    (void)byteOffset;
    return (hwReady && isPlaying) ? kIOReturnSuccess : kIOReturnNotReady;
}

// ==================== Capture Control ====================

IOReturn RedrixSOFAudioDevice::startCaptureGated() {
    if (!hwReady || !capDmaBuf || !capBdlBuf) return kIOReturnNotReady;
    if (isCapturing) return kIOReturnSuccess;

    UInt32 numBdl = (kRedrixSOF_CapBufferSize + PAGE_SIZE - 1) / PAGE_SIZE;

    // Enable INTCTL for capture stream
    wr32(hdaBase, HDA_INTCTL, rd32(hdaBase, HDA_INTCTL) | (1U << 31) | (1U << 30) | (1U << capIdx));

    // Program HDA capture stream
    streamReset(hdaBase, capSd);
    UInt64 bdlPhys = capBdlBuf->getPhysicalAddress();
    wr32(hdaBase, capSd + SD_REG_BDLPL, (UInt32)(bdlPhys & 0xFFFFFFFF));
    wr32(hdaBase, capSd + SD_REG_BDLPU, (UInt32)(bdlPhys >> 32));
    wr32(hdaBase, capSd + SD_REG_CBL, kRedrixSOF_CapBufferSize);
    wr16(hdaBase, capSd + SD_REG_LVI, (UInt16)(numBdl - 1));
    wr16(hdaBase, capSd + SD_REG_FMT, 0x0043); // 48kHz, 32-bit, 4ch (Linux confirmed)
    wr8(hdaBase, capSd + 2, (UInt8)((capTag & 0xF) << 4));
    wr8(hdaBase, capSd, rd8(hdaBase, capSd) | SD_CTL_IOCE | 0x08 | 0x10);

    // PCM_PARAMS for capture (108-byte STREAM_PCM_PARAMS)
    { struct sof_ipc_pcm_params pcm;
      sof_pcm_params_init(&pcm, PIPE_DMIC_HOST, DIR_CAPTURE, FRAME_S32,
                          (uint16_t)capTag, kRedrixSOF_CapChannels /*4*/, 4 /*bytes*/,
                          (uint32_t)(capDmaBuf->getPhysicalAddress() & 0xFFFFFFFF),
                          numBdl, kRedrixSOF_CapBufferSize,
                          kRedrixSOF_CapBufferSize / 4);  // 4 periods per buffer
      volatile UInt8 *ob = dspBase + outboxOff;
      for (UInt32 i = 0; i < sizeof(pcm); i += 4) wr32(ob, i, *(UInt32*)((UInt8*)&pcm + i));
      wr32(dspBase, IPC_HIPCIDR, IPC_BUSY);
      if (!poll32(dspBase, IPC_HIPCIDA, IPC_DONE, IPC_DONE, 500000)) {
          return kIOReturnTimeout;
      }
      wr32(dspBase, IPC_HIPCIDA, rd32(dspBase, IPC_HIPCIDA) | IPC_DONE);
      wr32(dspBase, IPC_HIPCCTL, rd32(dspBase, IPC_HIPCCTL) | 0x02);
    }

    // Disable SPIB for capture stream (Linux: SPIB not needed for capture)
    if (spibCap) {
        wr32(hdaBase, spibCap + 0x04, rd32(hdaBase, spibCap + 0x04) & ~(1U << capIdx));
    }

    // Start DMA
    wr8(hdaBase, capSd + SD_REG_STS, 0x1C);
    wr8(hdaBase, capSd, rd8(hdaBase, capSd) | SD_CTL_RUN | SD_CTL_IOCE | 0x08 | 0x10);
    IODelay(500);

    // TRIG_START
    wr32(dspBase, IPC_HIPCIDA, rd32(dspBase, IPC_HIPCIDA) | IPC_DONE);
    wr32(dspBase, IPC_HIPCCTL, rd32(dspBase, IPC_HIPCCTL) | 0x02);
    IODelay(100);
    { struct { UInt32 s,c,id; } __attribute__((packed)) m = {12, 0x60040000, PIPE_DMIC_HOST};
      volatile UInt8 *ob = dspBase + outboxOff;
      for (UInt32 i = 0; i < 12; i += 4) wr32(ob, i, *(UInt32*)((UInt8*)&m + i));
      wr32(dspBase, IPC_HIPCIDR, IPC_BUSY);
      if (!poll32(dspBase, IPC_HIPCIDA, IPC_DONE, IPC_DONE, 500000)) {
          return kIOReturnTimeout;
      }
      wr32(dspBase, IPC_HIPCIDA, rd32(dspBase, IPC_HIPCIDA) | IPC_DONE);
      wr32(dspBase, IPC_HIPCCTL, rd32(dspBase, IPC_HIPCCTL) | 0x02);
    }

    isCapturing = true;
    return kIOReturnSuccess;
}

IOReturn RedrixSOFAudioDevice::stopCaptureGated() {
    if (!isCapturing) return kIOReturnSuccess;

    // Stop DMA
    wr8(hdaBase, capSd, rd8(hdaBase, capSd) & ~(UInt8)(SD_CTL_RUN | SD_CTL_IOCE | 0x08 | 0x10));

    // TRIG_STOP + PCM_FREE
    auto sendCapIpc = [&](UInt32 cmd) {
        wr32(dspBase, IPC_HIPCIDA, rd32(dspBase, IPC_HIPCIDA) | IPC_DONE);
        wr32(dspBase, IPC_HIPCCTL, rd32(dspBase, IPC_HIPCCTL) | 0x02);
        IODelay(100);
        struct { UInt32 s,c,id; } __attribute__((packed)) m = {12, cmd, PIPE_DMIC_HOST};
        volatile UInt8 *ob = dspBase + outboxOff;
        for (UInt32 i = 0; i < 12; i += 4) wr32(ob, i, *(UInt32*)((UInt8*)&m + i));
        wr32(dspBase, IPC_HIPCIDR, IPC_BUSY);
        poll32(dspBase, IPC_HIPCIDA, IPC_DONE, IPC_DONE, 500000);
        wr32(dspBase, IPC_HIPCIDA, rd32(dspBase, IPC_HIPCIDA) | IPC_DONE);
        wr32(dspBase, IPC_HIPCCTL, rd32(dspBase, IPC_HIPCCTL) | 0x02);
    };
    sendCapIpc(0x60050000); // TRIG_STOP
    sendCapIpc(0x60030000); // PCM_FREE

    bzero(capDmaBuf->getBytesNoCopy(), kRedrixSOF_CapBufferSize);
    isCapturing = false;
    return kIOReturnSuccess;
}

UInt32 RedrixSOFAudioDevice::getCapturePosition() {
    if (!hwReady) return 0;
    UInt32 dpib = rd32(hdaBase, HDA_VS_SDXDPIB_XBASE + HDA_VS_SDXDPIB_XINTERVAL * (UInt32)capIdx);
    return dpib / kRedrixSOF_CapBytesPerFrame;  // 16 bytes/frame (4ch S32)
}

// ==================== Public wrappers (serialize via commandGate) ====================
//
// Every UserClient-facing entry point and every internally-callable public
// API funnels through commandGate->runAction. Combined with setPowerState
// also running under the gate, this eliminates the PM-vs-userpath races
// that previously caused clamshell-sleep deadlocks (MMIO busy-wait hangs
// when a second thread wrote DSP/HDA registers mid-teardown).
//
// Position queries (getSamplePosition/getCapturePosition) and updateSPIB
// are intentionally NOT gated — they are high-frequency, side-effect-free
// reads (DPIB register / two-bool check) and don't touch DSP state.

IOReturn RedrixSOFAudioDevice::s_startPlayback(OSObject *o, void *, void *, void *, void *) {
    return static_cast<RedrixSOFAudioDevice *>(o)->startPlaybackGated();
}
IOReturn RedrixSOFAudioDevice::s_stopPlayback (OSObject *o, void *, void *, void *, void *) {
    return static_cast<RedrixSOFAudioDevice *>(o)->stopPlaybackGated();
}
IOReturn RedrixSOFAudioDevice::s_startCapture (OSObject *o, void *, void *, void *, void *) {
    return static_cast<RedrixSOFAudioDevice *>(o)->startCaptureGated();
}
IOReturn RedrixSOFAudioDevice::s_stopCapture  (OSObject *o, void *, void *, void *, void *) {
    return static_cast<RedrixSOFAudioDevice *>(o)->stopCaptureGated();
}

IOReturn RedrixSOFAudioDevice::startPlayback() {
    if (!commandGate) return kIOReturnNotReady;
    return commandGate->runAction(&s_startPlayback);
}
IOReturn RedrixSOFAudioDevice::stopPlayback() {
    if (!commandGate) return kIOReturnNotReady;
    return commandGate->runAction(&s_stopPlayback);
}
IOReturn RedrixSOFAudioDevice::startCapture() {
    if (!commandGate) return kIOReturnNotReady;
    return commandGate->runAction(&s_startCapture);
}
IOReturn RedrixSOFAudioDevice::stopCapture() {
    if (!commandGate) return kIOReturnNotReady;
    return commandGate->runAction(&s_stopCapture);
}

// ==================== IOUserClient ====================

OSDefineMetaClassAndStructors(RedrixSOFAudioUserClient, IOUserClient)

const IOExternalMethodDispatch RedrixSOFAudioUserClient::sMethods[kRedrixSOF_MethodCount] = {
    [kRedrixSOF_StartPlayback]  = { (IOExternalMethodAction)sStart,      0, 0, 0, 0 },
    [kRedrixSOF_StopPlayback]   = { (IOExternalMethodAction)sStop,       0, 0, 0, 0 },
    [kRedrixSOF_GetPosition]    = { (IOExternalMethodAction)sGetPos,     0, 0, 1, 0 },
    [kRedrixSOF_UpdateSPIB]     = { (IOExternalMethodAction)sUpdateSPIB, 1, 0, 0, 0 },
    [kRedrixSOF_StartCapture]   = { (IOExternalMethodAction)sStartCap,   0, 0, 0, 0 },
    [kRedrixSOF_StopCapture]    = { (IOExternalMethodAction)sStopCap,    0, 0, 0, 0 },
    [kRedrixSOF_GetCapPosition] = { (IOExternalMethodAction)sGetCapPos,  0, 0, 1, 0 },
};

bool RedrixSOFAudioUserClient::initWithTask(task_t owningTask, void *securityToken, UInt32 type) {
    if (!IOUserClient::initWithTask(owningTask, securityToken, type)) return false;
    clientTask = owningTask; device = nullptr;
    return true;
}

bool RedrixSOFAudioUserClient::start(IOService *provider) {
    if (!IOUserClient::start(provider)) return false;
    device = OSDynamicCast(RedrixSOFAudioDevice, provider);
    return device != nullptr;
}

void RedrixSOFAudioUserClient::stop(IOService *provider) { IOUserClient::stop(provider); }

IOReturn RedrixSOFAudioUserClient::clientClose() {
    if (device) {
        // Public API — runs under commandGate, safe from races.
        device->stopPlayback();
        device->stopCapture();
    }
    terminate(); return kIOReturnSuccess;
}

IOReturn RedrixSOFAudioUserClient::clientMemoryForType(UInt32 type, IOOptionBits *options, IOMemoryDescriptor **memory) {
    if (!device) return kIOReturnBadArgument;
    IOBufferMemoryDescriptor *buf = nullptr;
    if (type == kRedrixSOF_MemPlayback)    buf = device->getSharedBuffer();
    else if (type == kRedrixSOF_MemCapture) buf = device->getCaptureBuffer();
    else if (type == kRedrixSOF_MemFlags)   buf = device->getFlagsBuffer();
    if (!buf) return kIOReturnBadArgument;
    buf->retain();
    *memory = buf;
    *options = 0;
    return kIOReturnSuccess;
}

IOReturn RedrixSOFAudioUserClient::externalMethod(uint32_t selector, IOExternalMethodArguments *arguments,
    IOExternalMethodDispatch *dispatch, OSObject *target, void *reference) {
    if (selector >= kRedrixSOF_MethodCount) return kIOReturnBadArgument;
    return IOUserClient::externalMethod(selector, arguments,
        (IOExternalMethodDispatch *)&sMethods[selector], this, nullptr);
}

IOReturn RedrixSOFAudioUserClient::sStart(RedrixSOFAudioUserClient *t, void *r, IOExternalMethodArguments *a) {
    return t->device ? t->device->startPlayback() : kIOReturnNotReady;
}
IOReturn RedrixSOFAudioUserClient::sStop(RedrixSOFAudioUserClient *t, void *r, IOExternalMethodArguments *a) {
    return t->device ? t->device->stopPlayback() : kIOReturnNotReady;
}
IOReturn RedrixSOFAudioUserClient::sGetPos(RedrixSOFAudioUserClient *t, void *r, IOExternalMethodArguments *a) {
    if (!t->device) return kIOReturnNotReady;
    a->scalarOutput[0] = t->device->getSamplePosition();
    return kIOReturnSuccess;
}
IOReturn RedrixSOFAudioUserClient::sUpdateSPIB(RedrixSOFAudioUserClient *t, void *r, IOExternalMethodArguments *a) {
    return t->device ? t->device->updateSPIB((UInt32)a->scalarInput[0]) : kIOReturnNotReady;
}
IOReturn RedrixSOFAudioUserClient::sStartCap(RedrixSOFAudioUserClient *t, void *r, IOExternalMethodArguments *a) {
    return t->device ? t->device->startCapture() : kIOReturnNotReady;
}
IOReturn RedrixSOFAudioUserClient::sStopCap(RedrixSOFAudioUserClient *t, void *r, IOExternalMethodArguments *a) {
    return t->device ? t->device->stopCapture() : kIOReturnNotReady;
}
IOReturn RedrixSOFAudioUserClient::sGetCapPos(RedrixSOFAudioUserClient *t, void *r, IOExternalMethodArguments *a) {
    if (!t->device) return kIOReturnNotReady;
    a->scalarOutput[0] = t->device->getCapturePosition();
    return kIOReturnSuccess;
}
