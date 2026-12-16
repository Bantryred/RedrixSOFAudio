// Minimal IOKit stub - ONLY for host-side syntax checking of the kext on Linux
// (tests/host/syntax-check.sh).  Not used by the real build.

#ifndef IOKIT_STUB_H
#define IOKIT_STUB_H

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/types.h>

typedef uint8_t  UInt8;
typedef uint16_t UInt16;
typedef uint32_t UInt32;
typedef uint64_t UInt64;
typedef int8_t   SInt8;
typedef int16_t  SInt16;
typedef int32_t  SInt32;
typedef int64_t  SInt64;

typedef UInt32   IOOptionBits;
typedef UInt32   IOReturn;
typedef UInt64   IOByteCount;
typedef UInt64   IOPhysicalAddress;
typedef void    *task_t;
typedef unsigned long vm_size_t;
typedef unsigned long vm_address_t;
typedef uint64_t mach_vm_address_t;

#ifndef PAGE_SIZE
#define PAGE_SIZE 4096
#endif

#define kIOReturnSuccess     0
#define kIOReturnError       0xe00002bc
#define kIOReturnBadArgument 0xe00002c2
#define kIOReturnNotReady    0xe00002c3
#define kIOReturnTimeout     0xe00002d3
#define kIOReturnBusy        0xe00002d1
#define kIOReturnNoMemory    0xe00002bc
#define kIOPMAckImplied      0

#define kIOPMPowerOn         0x00000002
#define kIOPMDeviceUsable    0x00008000
#define kIOMessageSystemWillSleep          0xe0000280
#define kIOMessageDeviceWillPowerOff       0xe0000272
#define kIOPMMessageClamshellStateChange   0xe0000320
#define gIOGeneralInterest   "IOGeneralInterest"
#define kClamshellStateBit   0

#define kIOPCIConfigVendorID     0x00
#define kIOPCIConfigDeviceID     0x02
#define kIOPCIConfigBaseAddress0 0x10
#define kIOPCIConfigBaseAddress4 0x20

#define kIODirectionInOut            1
#define kIOMemoryPhysicallyContiguous 0x1000
#define kIOMapInhibitCache            0x0100
#define kIODMACommandOutputHost64     0x02
#define kNopCommand                   0

#define KERN_SUCCESS  0
typedef int kern_return_t;

typedef struct kmod_info { int dummy; } kmod_info_t;

#define KMOD_EXPLICIT_DECL(id, ver, start, stop) \
    static kern_return_t _kmod_decl_unused(void) { return KERN_SUCCESS; }
#define OSDeclareDefaultStructors(c) \
    public: \
    static void *metaCast(const char *s); \
    virtual ~c();
#define OSDefineMetaClassAndStructors(c, b) \
    void *c::metaCast(const char *s) { (void)s; return 0; } \
    c::~c() {}

#define OSDynamicCast(type, inst) static_cast<type *>(inst)
#define OSMemberFunctionCast(type, obj, fn) ((type)nullptr)

extern task_t kernel_task;

static inline void IOSleep(unsigned ms) { usleep(ms * 1000); }
static inline void IODelay(unsigned us) { usleep(us); }
static inline void *IOMalloc(size_t n) { return malloc(n); }
static inline void IOFree(void *p, size_t n) { (void)n; free(p); }

#endif // IOKIT_STUB_H
