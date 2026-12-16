// Minimal IOKit class stubs for the host syntax check.  See IOTypes.h.

#ifndef IOKIT_STUB_CLASSES_H
#define IOKIT_STUB_CLASSES_H

#include "IOTypes.h"

class OSObject {
public:
    virtual ~OSObject();
    virtual void retain();
    virtual void release();
};

class OSDictionary : public OSObject {
};

class OSIterator : public OSObject {
public:
    virtual OSObject *getNextObject();
};

struct IOPMPowerState { unsigned long a, b, c, d, e, f, g, h, i, j, k, l; };

class IOWorkLoop;
class IOMemoryMap;
class IOMemoryDescriptor;
class IONotifier;
class IOPMrootDomain;
class IOPCIDevice;
class IOExternalMethodArguments;
class IOExternalMethodDispatch;

class IOService : public OSObject {
public:
    virtual bool init(OSDictionary *dict = nullptr);
    virtual void free();
    virtual IOService *probe(IOService *provider, SInt32 *score);
    virtual bool start(IOService *provider);
    virtual void stop(IOService *provider);
    virtual IOReturn setPowerState(unsigned long powerStateOrdinal, IOService *whatDevice);
    virtual bool setProperty(const char *key, const char *value);
    virtual bool setProperty(const char *key, bool value);
    virtual bool setProperty(const char *key, UInt64 value);
    virtual void registerService();
    virtual IOWorkLoop *getWorkLoop() const;
    virtual IOPMrootDomain *getPMRootDomain();
    virtual void PMinit();
    virtual void PMstop();
    virtual IOReturn registerPowerDriver(IOService *controllingDriver, IOPMPowerState *powerStates, unsigned long numberOfStates);
    virtual IOReturn joinPMtree(IOService *driver);
    static OSDictionary *serviceMatching(const char *className);
    static OSIterator *getMatchingServices(OSDictionary *matching);
};

class IOPCIDevice : public IOService {
public:
    virtual UInt8  configRead8(UInt8 offset);
    virtual UInt16 configRead16(UInt8 offset);
    virtual UInt32 configRead32(UInt8 offset);
    virtual void   configWrite8(UInt8 offset, UInt8 value);
    virtual void   configWrite16(UInt8 offset, UInt16 value);
    virtual void   configWrite32(UInt8 offset, UInt32 value);
    virtual bool   open(IOService *forClient);
    virtual void   close(IOService *forClient);
    virtual void   setIOEnable(bool enable);
    virtual void   setBusMasterEnable(bool enable);
    virtual void   setMemoryEnable(bool enable);
    virtual IOMemoryMap *mapDeviceMemoryWithRegister(UInt8 reg);
};

class IOMemoryMap : public OSObject {
public:
    virtual void *getVirtualAddress();
    virtual IOByteCount getLength();
};

class IOMemoryDescriptor : public OSObject {
public:
    virtual IOMemoryMap *map(IOOptionBits options = 0);
    static IOMemoryDescriptor *withPhysicalAddress(IOPhysicalAddress address,
                                                   IOByteCount withLength,
                                                   int withDirection);
};

class IOBufferMemoryDescriptor : public IOMemoryDescriptor {
public:
    static IOBufferMemoryDescriptor *inTaskWithPhysicalMask(task_t inTask,
            IOOptionBits options, IOByteCount capacity, mach_vm_address_t physicalMask);
    static IOBufferMemoryDescriptor *inTaskWithOptions(task_t inTask, IOOptionBits options,
                                                       IOByteCount capacity, IOByteCount alignment);
    virtual IOReturn prepare(IOOptionBits options = 0);
    virtual IOReturn complete(IOOptionBits options = 0);
    virtual void *getBytesNoCopy();
    virtual IOPhysicalAddress getPhysicalAddress();
    virtual IOPhysicalAddress getPhysicalSegment(IOByteCount offset, IOByteCount *length,
                                                 IOOptionBits options = 0);
    virtual IOByteCount getLength();
};

class IODMACommand : public OSObject {
public:
    struct Segment64 { UInt64 fIOVMAddr; UInt64 fLength; };
    enum { kMapped = 0 };
    static IODMACommand *withSpecification(int outSeg, UInt8 addrBits, UInt64 maxTransferSize,
                                           int mapType, UInt32 maxAddressBits, UInt32 alignMask);
    virtual IOReturn setMemoryDescriptor(const IOMemoryDescriptor *mem, bool autoBit = true);
    virtual IOReturn clearMemoryDescriptor(bool autoBit = true);
    virtual IOReturn gen64IOVMSegments(UInt64 *offset, Segment64 *segments, UInt32 *numSegments);
};

class IONotifier : public OSObject {
public:
    virtual bool remove();
};

typedef IOReturn (*IOInterestHandler)(void *target, void *refCon, UInt32 messageType,
                                      IOService *provider, void *messageArg, vm_size_t argSize);

class IOPMrootDomain : public IOService {
public:
    virtual IONotifier *registerInterest(const char *type, IOInterestHandler handler,
                                          void *target, void *refCon);
};

class IOCommandGate : public OSObject {
public:
    typedef IOReturn (*Action)(OSObject *owner, void *arg0, void *arg1, void *arg2, void *arg3);
    static IOCommandGate *commandGate(OSObject *owner);
    virtual IOReturn runAction(Action action);
    virtual IOReturn runAction(Action action, void *arg0);
    virtual IOReturn runAction(Action action, void *arg0, void *arg1);
    virtual IOReturn runAction(Action action, void *arg0, void *arg1, void *arg2, void *arg3);
};

class IOWorkLoop : public OSObject {
public:
    virtual void addEventSource(OSObject *source);
    virtual void removeEventSource(OSObject *source);
};

class IOTimerEventSource : public OSObject {
public:
    typedef void (*Action)(OSObject *owner, IOTimerEventSource *sender);
    static IOTimerEventSource *timerEventSource(OSObject *owner, Action action);
    virtual IOReturn setTimeoutMS(UInt32 ms);
    virtual void cancelTimeout();
};

typedef IOReturn (*IOExternalMethodAction)(OSObject *target, void *reference,
                                           IOExternalMethodArguments *arguments);

struct IOExternalMethodDispatch {
    IOExternalMethodAction function;
    uint32_t checkScalarInputCount;
    uint32_t checkStructureInputSize;
    uint32_t checkScalarOutputCount;
    uint32_t checkStructureOutputSize;
};

struct IOExternalMethodArguments {
    uint64_t *scalarInput;
    uint32_t  scalarInputCount;
    void     *structureInput;
    uint32_t  structureInputSize;
    uint64_t *scalarOutput;
    uint32_t  scalarOutputCount;
    void     *structureOutput;
    uint32_t  structureOutputSize;
};

class IOUserClient : public IOService {
public:
    virtual bool initWithTask(task_t owningTask, void *securityToken, UInt32 type);
    virtual IOReturn clientClose();
    virtual IOReturn clientMemoryForType(UInt32 type, IOOptionBits *options,
                                         IOMemoryDescriptor **memory);
    virtual IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *arguments,
                                    IOExternalMethodDispatch *dispatch,
                                    OSObject *target, void *reference);
    virtual IOReturn terminate();
};

#endif // IOKIT_STUB_CLASSES_H
