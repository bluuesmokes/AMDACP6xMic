//
//  AMDACP6xAudioEngine.hpp
//  AMDACP6xMic
//

#ifndef AMDACP6xMic_AudioEngine_hpp
#define AMDACP6xMic_AudioEngine_hpp

#include "IOAudioEngine.h"
#include "IOAudioStream.h"
#include "IOAudioDefines.h"
#include "IOAudioTypes.h"

#include <IOKit/IOTimerEventSource.h>

class AMDACP6xAudioDevice;

class AMDACP6xAudioEngine : public IOAudioEngine {
    OSDeclareDefaultStructors(AMDACP6xAudioEngine);

public:
    bool initWithDevice(AMDACP6xAudioDevice *device);
    void free() override;
    bool initHardware(IOService *provider) override;
    void stop(IOService *provider) override;

    IOReturn performAudioEngineStart() override;
    IOReturn performAudioEngineStop() override;
    UInt32 getCurrentSampleFrame() override;
    IOReturn convertInputSamples(const void *sampleBuf, void *destBuf,
                                 UInt32 firstSampleFrame, UInt32 numSampleFrames,
                                 const IOAudioStreamFormat *streamFormat,
                                 IOAudioStream *audioStream) override;

private:
    AMDACP6xAudioDevice *device {nullptr};
    IOTimerEventSource *timer {nullptr};
    bool running {false};
    UInt64 startByteCount {0};
    UInt64 lastWrapIndex {0};
    bool dcPrimed {false};
    float dcPrevIn[2] {0.0f, 0.0f};
    float dcPrevOut[2] {0.0f, 0.0f};
    SInt32 volume {100};

    bool createControls();
    static IOReturn volumeChangeHandler(OSObject *target, IOAudioControl *control,
                                        SInt32 oldValue, SInt32 newValue);
    UInt64 relativeFrames() const;
    void checkWrap();
    static void timerFired(OSObject *owner, IOTimerEventSource *sender);
};

#endif
