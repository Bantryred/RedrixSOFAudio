#ifndef RedrixSOFAudioDevice_hpp
#define RedrixSOFAudioDevice_hpp

#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/IOCommandGate.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/IOTimerEventSource.h>
#include <IOKit/pci/IOPCIDevice.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/pwr_mgt/RootDomain.h>

// UserClient method selectors
enum {
    kRedrixSOF_StartPlayback  = 0,
    kRedrixSOF_StopPlayback   = 1,
    kRedrixSOF_GetPosition    = 2,
    kRedrixSOF_UpdateSPIB     = 3,
    kRedrixSOF_StartCapture   = 4,
    kRedrixSOF_StopCapture    = 5,
    kRedrixSOF_GetCapPosition = 6,
    kRedrixSOF_MethodCount    = 7
};

// Shared buffer memory types for clientMemoryForType
enum {
    kRedrixSOF_MemPlayback = 0,
    kRedrixSOF_MemCapture  = 1,
    // A single 4 KiB page of coordination flags shared with the plugin.
    // Byte 0: clamshell-muted. When non-zero, the plugin bzero's its own
    // just-written output region in DoIOOperation(WriteMix) so the audio
    // stream is digitally silenced at the source — without touching HDA
    // DMA or the DSP (avoids the PCM_PARAMS/FAILED-core-power breakage
    // that a hardware-level pause would cause).
    kRedrixSOF_MemFlags    = 2
};

// Byte offsets within the kRedrixSOF_MemFlags page.
#define kRedrixSOF_FlagOff_ClamshellMuted  0

#define kRedrixSOF_BufferFrames    16384
#define kRedrixSOF_BytesPerFrame   4       // S16 stereo (playback)
#define kRedrixSOF_BufferSize      (kRedrixSOF_BufferFrames * kRedrixSOF_BytesPerFrame)
// DMIC capture: 4ch S32 @ 48kHz (confirmed by Linux hw_params)
#define kRedrixSOF_CapChannels     4
#define kRedrixSOF_CapBytesPerFrame (kRedrixSOF_CapChannels * 4)  // 16
#define kRedrixSOF_CapBufferSize   (kRedrixSOF_BufferFrames * kRedrixSOF_CapBytesPerFrame)

class RedrixSOFAudioUserClient;

class RedrixSOFAudioDevice : public IOService {
    OSDeclareDefaultStructors(RedrixSOFAudioDevice)
    friend class RedrixSOFAudioUserClient;

public:
    bool init(OSDictionary *dict = nullptr) override;
    void free() override;
    IOService *probe(IOService *provider, SInt32 *score) override;
    bool start(IOService *provider) override;
    void stop(IOService *provider) override;

    IOReturn setPowerState(unsigned long powerStateOrdinal, IOService *whatDevice) override;

    // Playback (called by UserClient — serialized via commandGate)
    IOReturn startPlayback();
    IOReturn stopPlayback();
    UInt32   getSamplePosition();
    IOReturn updateSPIB(UInt32 byteOffset);
    IOBufferMemoryDescriptor *getSharedBuffer() { return sharedDmaBuf; }

    // Capture (called by UserClient — serialized via commandGate)
    IOReturn startCapture();
    IOReturn stopCapture();
    UInt32   getCapturePosition();
    IOBufferMemoryDescriptor *getCaptureBuffer() { return capDmaBuf; }

private:
    IOPCIDevice *pciDevice;
    IOMemoryMap *hdaBarMap;
    IOMemoryMap *dspBarMap;

    // Saved from start() for UserClient use
    volatile UInt8 *hdaBase;
    volatile UInt8 *dspBase;
    UInt32 ppCap, spibCap, mlCap;
    int sIdx;                  // playback stream index
    UInt32 sTag, sd;           // playback stream tag & SD offset
    int capIdx;                // capture stream index
    UInt32 capTag, capSd;      // capture stream tag & SD offset
    UInt32 outboxOff;
    bool hwReady;
    bool isPlaying;
    bool isCapturing;
    UInt32 activePlaybackHost;  // comp_id of active playback pipeline HOST
    bool lastJackState;         // true = headphone inserted
    IOTimerEventSource *jackTimer;
    void jackPoll(IOTimerEventSource *sender);

    // Serialization: all hw-touching paths (setPowerState, UserClient methods,
    // WillSleep message, jackPoll) run on the same workloop via commandGate.
    // Eliminates races between PM callbacks and user path — the root cause
    // of clamshell-sleep deadlocks.
    IOCommandGate     *commandGate;
    IOPMrootDomain    *rootDomain;
    // Notifier from registerInterest(gIOGeneralInterest, ...). THIS is how
    // we receive system-level messages like kIOMessageSystemWillSleep and
    // kIOPMMessageClamshellStateChange. registerInterestedDriver (PM-state
    // interest) does NOT receive them.
    IONotifier        *powerNotifier;

    static IOReturn    sPowerInterestHandler(void *target, void *refCon,
                                             UInt32 messageType, IOService *provider,
                                             void *messageArg, vm_size_t argSize);

    // Gated implementations. Callers must already hold workloop (either via
    // commandGate->runAction, or by running inside a workloop event source
    // callback such as jackPoll).
    IOReturn setPowerStateGated(unsigned long powerStateOrdinal);
    IOReturn startPlaybackGated();
    IOReturn stopPlaybackGated();
    IOReturn startCaptureGated();
    IOReturn stopCaptureGated();
    void     handleWillSleepGated();
    // Clamshell state change — fires on short clamshell close where the
    // system never reaches kIOMessageSystemWillSleep. Pauses HDA DMA so the
    // ring buffer can't loop audibly, and resumes it on open.
    void     handleClamshellChangeGated(bool closed);

    // Fast mute: codec mute (RT5682S / MAX98390) + DMA buffer bzero. Called on the
    // kIOMessageSystemWillSleep early notification and at shutdownDSP entry,
    // so the PM sleep window cannot produce "last-frame looping" audio.
    void     fastMute();

    // IOCommandGate::Action static wrappers.
    static IOReturn s_setPowerState(OSObject *o, void *a0, void *, void *, void *);
    static IOReturn s_startPlayback(OSObject *o, void *, void *, void *, void *);
    static IOReturn s_stopPlayback (OSObject *o, void *, void *, void *, void *);
    static IOReturn s_startCapture (OSObject *o, void *, void *, void *, void *);
    static IOReturn s_stopCapture  (OSObject *o, void *, void *, void *, void *);
    static IOReturn s_handleWillSleep(OSObject *o, void *, void *, void *, void *);
    static IOReturn s_handleClamshellChange(OSObject *o, void *closed, void *, void *, void *);

    // Hardware init (called from start() and setPowerState on wake)
    bool initDSP();
    // Milestone marker for bring-up: written to the provider (IOPCIDevice, which
    // survives when start() fails and our instance is torn down) + IOLog.
    // stage() appends to a rolling trace ("Redrix-Trace") and keeps the latest
    // milestone in "Redrix-Stage".
    void stage(const char *msg);
    void stagef(const char *fmt, ...);
    char stageTrace[768];
    // Full DSP/HDA teardown. Polls DSP_ADSPCS (50 ms) and HDA GCTL
    // reset (100 ms) — safe when caller knows hardware is live. Used by
    // startPlayback/startCapture error-recovery paths.
    void shutdownDSPGated();
    // Sleep-path teardown. NO MMIO polls, NO HDA reset, NO IPC. Only codec
    // mute + state reset. Avoids the kernel deadlock observed on long
    // clamshell close: macOS PM can start gating PCI power before
    // setPowerState(0) returns, turning any rd32(hdaBase,...) into an
    // infinite hang on the PCI bus with no panic log. Wake's initDSP()
    // rebuilds everything anyway, so the sleep-side teardown is pointless
    // work — delegate it to the PCI D3 auto-power transition.
    void shutdownForSleepGated();

    // I2C bus (LPSS DesignWare) + codecs
    IOPCIDevice *i2cPciDevice;
    IOMemoryMap *i2cBarMap;
    volatile UInt8 *i2cBase;
    UInt16       i2cTarget;          // currently programmed DW_IC_TAR
    bool initI2C();
    bool i2cSelect(UInt16 addr);
    bool i2cXfer(UInt16 addr, const UInt8 *wbuf, UInt32 wlen, UInt8 *rbuf, UInt32 rlen);

    // RT5682S headset codec (16-bit reg / 16-bit val, addr 0x1A)
    bool   initRT5682S();
    bool   i2cWrite16At(UInt16 addr, UInt16 reg, UInt16 val);
    UInt16 i2cRead16At(UInt16 addr, UInt16 reg);
    bool   i2cWrite16(UInt16 reg, UInt16 val) { return i2cWrite16At(0x1A, reg, val); }
    UInt16 i2cRead16(UInt16 reg)              { return i2cRead16At(0x1A, reg); }
    void   rt5682sUpdateBits(UInt16 reg, UInt16 mask, UInt16 val);
    void   rt5682sCalibrate();
    void   rt5682sInitJackDetect();
    void   rt5682sInitDai();
    bool   rt5682sHeadphonePower(bool on);
    void   rt5682sMute(bool mute);

    // 4x MAX98390 speaker amps (16-bit reg / 8-bit val)
    bool   max98390Write(UInt16 addr, UInt16 reg, UInt8 val);
    bool   max98390Read(UInt16 addr, UInt16 reg, UInt8 *val);
    void   max98390UpdateBits(UInt16 addr, UInt16 reg, UInt8 mask, UInt8 val);
    bool   initMax98390();
    void   max98390Enable(bool on);
    void   max98390SetMute(bool mute);
    bool   max98390MuteState;      // current soft-mute state

    // Playback shared DMA buffer
    IOBufferMemoryDescriptor *sharedDmaBuf;
    IOBufferMemoryDescriptor *sharedBdlBuf;

    // Capture shared DMA buffer
    IOBufferMemoryDescriptor *capDmaBuf;
    IOBufferMemoryDescriptor *capBdlBuf;

    // Coordination flag page shared with the plugin (see kRedrixSOF_MemFlags).
    // The plugin maps this read-only-ish page via IOConnectMapMemory64 and
    // checks flagsBuf[kRedrixSOF_FlagOff_ClamshellMuted] on every IO cycle.
    IOBufferMemoryDescriptor *flagsBuf;
public:
    IOBufferMemoryDescriptor *getFlagsBuffer() { return flagsBuf; }
};

class RedrixSOFAudioUserClient : public IOUserClient {
    OSDeclareDefaultStructors(RedrixSOFAudioUserClient)
public:
    bool initWithTask(task_t owningTask, void *securityToken, UInt32 type) override;
    bool start(IOService *provider) override;
    void stop(IOService *provider) override;
    IOReturn clientClose() override;
    IOReturn clientMemoryForType(UInt32 type, IOOptionBits *options,
                                 IOMemoryDescriptor **memory) override;
    IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *arguments,
                           IOExternalMethodDispatch *dispatch, OSObject *target,
                           void *reference) override;
private:
    RedrixSOFAudioDevice *device;
    task_t clientTask;
    static IOReturn sStart(RedrixSOFAudioUserClient *t, void *r, IOExternalMethodArguments *a);
    static IOReturn sStop(RedrixSOFAudioUserClient *t, void *r, IOExternalMethodArguments *a);
    static IOReturn sGetPos(RedrixSOFAudioUserClient *t, void *r, IOExternalMethodArguments *a);
    static IOReturn sUpdateSPIB(RedrixSOFAudioUserClient *t, void *r, IOExternalMethodArguments *a);
    static IOReturn sStartCap(RedrixSOFAudioUserClient *t, void *r, IOExternalMethodArguments *a);
    static IOReturn sStopCap(RedrixSOFAudioUserClient *t, void *r, IOExternalMethodArguments *a);
    static IOReturn sGetCapPos(RedrixSOFAudioUserClient *t, void *r, IOExternalMethodArguments *a);
    static const IOExternalMethodDispatch sMethods[kRedrixSOF_MethodCount];
};

#endif
