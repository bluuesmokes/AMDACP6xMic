//
//  AMDACP6xAudioEngine.cpp
//  AMDACP6xMic
//

#include "AMDACP6xAudioEngine.hpp"
#include "AMDACP6xAudioDevice.hpp"
#include "ACP6xRegisters.h"

#include "IOAudioLevelControl.h"
#include "IOAudioControl.h"

#include <IOKit/IOLib.h>
#include <kern/clock.h>

#define super IOAudioEngine
OSDefineMetaClassAndStructors(AMDACP6xAudioEngine, IOAudioEngine)

#define LOG(fmt, ...) IOLog("AMDACP6xMic: " fmt "\n", ##__VA_ARGS__)

namespace {

constexpr UInt32 kTimerPeriodMS = 5;
constexpr UInt64 kNanosPerSecond = 1000000000ULL;
constexpr SInt32 kMaxVolume = 100;
constexpr float kSoftwareGain = 3.0f;

UInt64 framesToNanos(UInt64 frames) {
    return (frames / acp6x::kSampleRate) * kNanosPerSecond +
           ((frames % acp6x::kSampleRate) * kNanosPerSecond) / acp6x::kSampleRate;
}

} // namespace

bool AMDACP6xAudioEngine::initWithDevice(AMDACP6xAudioDevice *owner) {
    if (!owner || !super::init(nullptr)) return false;
    device = owner;
    return true;
}

bool AMDACP6xAudioEngine::initHardware(IOService *provider) {
    if (!super::initHardware(provider)) return false;
    if (!device) return false;

    setDescription("AMD ACP6x Digital Microphone");

    IOAudioSampleRate rate = { acp6x::kSampleRate, 0 };
    setSampleRate(&rate);
    setNumSampleFramesPerBuffer(acp6x::kFrames);
    setInputSampleOffset(acp6x::kInputSampleOffset);

    IOAudioStream *stream = new IOAudioStream;
    if (!stream || !stream->initWithAudioEngine(this, kIOAudioStreamDirectionInput, 1, "Input")) {
        LOG("cannot create input stream");
        OSSafeReleaseNULL(stream);
        return false;
    }

    IOAudioStreamFormat format = {
        acp6x::kChannels,
        kIOAudioStreamSampleFormatLinearPCM,
        kIOAudioStreamNumericRepresentationSignedInt,
        32,
        32,
        kIOAudioStreamAlignmentLowByte,
        kIOAudioStreamByteOrderLittleEndian,
        true,
        0
    };

    stream->setTerminalType(INPUT_MICROPHONE);
    stream->setSampleBuffer(device->ringBytesPtr(), device->ringBytes());
    stream->addAvailableFormat(&format, &rate, &rate);
    stream->setFormat(&format);
    addAudioStream(stream);
    stream->release();

    if (!createControls()) {
        setProperty("PDMVolumeControl", "unavailable");
    }

    timer = IOTimerEventSource::timerEventSource(this, timerFired);
    if (!timer || !getWorkLoop() || getWorkLoop()->addEventSource(timer) != kIOReturnSuccess) {
        LOG("cannot create the engine timer");
        OSSafeReleaseNULL(timer);
        return false;
    }

    LOG("input engine ready: %u Hz, %u ch, 32-bit, %u frames, ring %u bytes",
        acp6x::kSampleRate, acp6x::kChannels, acp6x::kFrames, acp6x::kRingBytes);
    return true;
}

bool AMDACP6xAudioEngine::createControls() {
    IOAudioLevelControl *control = IOAudioLevelControl::createVolumeControl(
        kMaxVolume, 0, kMaxVolume,
        static_cast<IOFixed>((-22 << 16) + 32768), 0,
        kIOAudioControlChannelIDAll, kIOAudioControlChannelNameAll,
        0, kIOAudioControlUsageInput);
    if (!control) return false;

    control->setValueChangeHandler(volumeChangeHandler, this);
    addDefaultAudioControl(control);
    control->release();

    setProperty("PDMVolumeControl", "input volume 0-100");
    setProperty("PDMSoftwareGain", static_cast<unsigned long long>(kSoftwareGain * 1000.0f), 32);
    return true;
}

IOReturn AMDACP6xAudioEngine::volumeChangeHandler(OSObject *target, IOAudioControl *control,
                                                   SInt32 oldValue, SInt32 newValue) {
    AMDACP6xAudioEngine *that = OSDynamicCast(AMDACP6xAudioEngine, target);
    if (!that) return kIOReturnBadArgument;
    if (newValue < 0) newValue = 0;
    if (newValue > kMaxVolume) newValue = kMaxVolume;
    that->volume = newValue;
    that->setProperty("PDMVolume", static_cast<unsigned long long>(newValue), 32);
    return kIOReturnSuccess;
}

void AMDACP6xAudioEngine::stop(IOService *provider) {
    running = false;
    if (timer) {
        timer->cancelTimeout();
        if (getWorkLoop()) getWorkLoop()->removeEventSource(timer);
    }
    super::stop(provider);
}

void AMDACP6xAudioEngine::free() {
    OSSafeReleaseNULL(timer);
    super::free();
}

UInt64 AMDACP6xAudioEngine::relativeFrames() const {
    if (!device) return 0;
    UInt64 bytes = device->linearByteCount();
    if (bytes < startByteCount) return 0;
    return (bytes - startByteCount) / acp6x::kFrameBytes;
}

IOReturn AMDACP6xAudioEngine::performAudioEngineStart() {
    if (!device) return kIOReturnNotReady;

    device->clearRing();
    IOReturn result = device->startPdm();
    if (result != kIOReturnSuccess) {
        LOG("failed to start PDM: 0x%x", result);
        return result;
    }

    startByteCount = device->linearByteCount();
    lastWrapIndex = 0;
    dcPrimed = false;
    dcPrevIn[0] = dcPrevIn[1] = 0.0f;
    dcPrevOut[0] = dcPrevOut[1] = 0.0f;
    running = true;

    AbsoluteTime stamp = 0;
    clock_get_uptime(&stamp);
    takeTimeStamp(false, &stamp);

    if (timer) timer->setTimeoutMS(kTimerPeriodMS);
    setProperty("PDMEngineState", "running");
    setProperty("PDMBaselineBytes", static_cast<unsigned long long>(startByteCount), 64);
    setProperty("PDMInputOffsetFrames", static_cast<unsigned long long>(acp6x::kInputSampleOffset), 32);
    setProperty("PDMSampleRate", static_cast<unsigned long long>(acp6x::kSampleRate), 32);
    LOG("input engine started (baseline bytes %llu)",
        static_cast<unsigned long long>(startByteCount));
    return kIOReturnSuccess;
}

IOReturn AMDACP6xAudioEngine::performAudioEngineStop() {
    running = false;
    if (timer) timer->cancelTimeout();
    if (device) {
        setProperty("PDMLastPositionFrames", static_cast<unsigned long long>(relativeFrames()), 64);
        IOReturn result = device->stopPdm();
        if (result != kIOReturnSuccess) {
            LOG("PDM stop returned 0x%x", result);
        }
    }
    setProperty("PDMEngineState", "stopped");
    LOG("input engine stopped");
    return kIOReturnSuccess;
}

UInt32 AMDACP6xAudioEngine::getCurrentSampleFrame() {
    if (!running) return 0;
    return static_cast<UInt32>(relativeFrames() % acp6x::kFrames);
}

void AMDACP6xAudioEngine::checkWrap() {
    if (!running) return;

    UInt64 now = 0;
    clock_get_uptime(&now);

    UInt64 frames = relativeFrames();
    UInt64 wrap = frames / acp6x::kFrames;
    if (wrap <= lastWrapIndex) return;

    UInt64 firstWrapToReport = lastWrapIndex + 1;
    if (wrap - lastWrapIndex > 64) {
        firstWrapToReport = wrap - 1;
        LOG("wrap backlog: frames=%llu detected wrap=%llu last=%llu",
            static_cast<unsigned long long>(frames),
            static_cast<unsigned long long>(wrap),
            static_cast<unsigned long long>(lastWrapIndex));
    }

    for (UInt64 index = firstWrapToReport; index <= wrap; index++) {
        UInt64 framesSinceWrap = frames - index * acp6x::kFrames;
        UInt64 deltaTicks = 0;
        nanoseconds_to_absolutetime(framesToNanos(framesSinceWrap), &deltaTicks);
        AbsoluteTime stamp = now - deltaTicks;
        takeTimeStamp(true, &stamp);
        if (index <= 5) {
            LOG("wrap %llu at frame %llu (since wrap %llu)",
                static_cast<unsigned long long>(index),
                static_cast<unsigned long long>(frames),
                static_cast<unsigned long long>(framesSinceWrap));
        }
    }
    lastWrapIndex = wrap;
    setProperty("PDMLastWrap", static_cast<unsigned long long>(wrap), 64);
    setProperty("PDMLastFrame", static_cast<unsigned long long>(frames), 64);
    setProperty("PDMLastByteCount", static_cast<unsigned long long>(device ? device->linearByteCount() : 0), 64);
}

void AMDACP6xAudioEngine::timerFired(OSObject *owner, IOTimerEventSource *sender) {
    AMDACP6xAudioEngine *self = OSDynamicCast(AMDACP6xAudioEngine, owner);
    if (!self || !self->running) return;
    self->checkWrap();
    sender->setTimeoutMS(kTimerPeriodMS);
}

IOReturn AMDACP6xAudioEngine::convertInputSamples(const void *sampleBuf, void *destBuf,
                                                  UInt32 firstSampleFrame, UInt32 numSampleFrames,
                                                  const IOAudioStreamFormat *streamFormat,
                                                  IOAudioStream *audioStream) {
    const UInt32 channels = streamFormat->fNumChannels;
    const SInt32 *input = static_cast<const SInt32 *>(sampleBuf) + firstSampleFrame * channels;
    float *output = static_cast<float *>(destBuf);

    if (numSampleFrames == 0) return kIOReturnSuccess;

    if (channels == 2) {
        if (!dcPrimed) {
            dcPrevIn[0] = static_cast<float>(input[0]) / 2147483648.0f;
            dcPrevIn[1] = static_cast<float>(input[1]) / 2147483648.0f;
            dcPrevOut[0] = dcPrevOut[1] = 0.0f;
            dcPrimed = true;
        }
        const float r = 0.995f;
        const float gain = (static_cast<float>(volume) / static_cast<float>(kMaxVolume)) * kSoftwareGain;
        while (numSampleFrames-- > 0) {
            for (UInt32 ch = 0; ch < 2; ch++) {
                float x = static_cast<float>(input[ch]) / 2147483648.0f;
                float y = x - dcPrevIn[ch] + r * dcPrevOut[ch];
                dcPrevIn[ch] = x;
                dcPrevOut[ch] = y;
                y *= gain;
                if (y > 1.0f) y = 1.0f;
                else if (y < -1.0f) y = -1.0f;
                output[ch] = y;
            }
            input += 2;
            output += 2;
        }
        return kIOReturnSuccess;
    }

    UInt32 samples = numSampleFrames * channels;
    while (samples-- > 0) {
        *output++ = static_cast<float>(*input++) / 2147483648.0f;
    }
    return kIOReturnSuccess;
}
