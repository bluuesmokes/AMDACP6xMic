//
//  AMDACP6xAudioDevice.hpp
//  AMDACP6xMic
//

#ifndef AMDACP6xMic_AudioDevice_hpp
#define AMDACP6xMic_AudioDevice_hpp

#include "IOAudioDevice.h"
#include "IOAudioDefines.h"
#include "IOAudioTypes.h"

#include <IOKit/pci/IOPCIDevice.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOTimerEventSource.h>
#include <kern/thread_call.h>
#include <libkern/OSKextLib.h>

class AMDACP6xAudioEngine;

class AMDACP6xAudioDevice : public IOAudioDevice {
    OSDeclareDefaultStructors(AMDACP6xAudioDevice);

public:
    IOService *probe(IOService *provider, SInt32 *score) override;
    bool initHardware(IOService *provider) override;
    void stop(IOService *provider) override;
    void free() override;
    IOReturn performPowerStateChange(IOAudioDevicePowerState oldPowerState,
                                     IOAudioDevicePowerState newPowerState,
                                     UInt32 *microsecondsUntilComplete) override;

    // Hardware access used by the engine
    UInt32 readReg(UInt32 offset) const;
    void writeReg(UInt32 offset, UInt32 value);
    UInt64 linearByteCount() const;
    bool configureDma();
    IOReturn startPdm();
    IOReturn stopPdm();
    void clearRing();

    UInt8 *ringBytesPtr() const;
    UInt32 ringBytes() const;

private:
    IOPCIDevice *pciDevice {nullptr};
    IOMemoryMap *barMap {nullptr};
    volatile UInt8 *bar {nullptr};
    IOBufferMemoryDescriptor *ringDesc {nullptr};
    UInt64 ringPhys {0};
    bool dmaPrepared {false};
    bool hardwareStarted {false};
    UInt8 pciRevision {0};
    UInt32 pinConfig {0};
    UInt32 pgfsmStatus {0};

    IOTimerEventSource *familyTimer {nullptr};
    thread_call_t familyLoadCall {nullptr};
    UInt32 familyWaitTicks {0};
    UInt32 familyNextRequest {2};
    volatile OSReturn familyLoadResult {0};
    bool grafted {false};

    void setMicState(const char *state);
    bool startFamilyWait();
    static void familyTimerFired(OSObject *owner, IOTimerEventSource *sender);
    static void requestFamilyLoad(thread_call_param_t owner, thread_call_param_t);
    int graftAppleFamily();
    bool startHardware();
    bool createAudioEngine();

    IOReturn acpPowerOn();
    IOReturn acpReset();
    IOReturn acpInit();
    IOReturn acpDeinit();
};

#endif
