// capture_test.m - list CoreAudio input devices and record from one to a WAV file
// using a HAL AudioUnit bound directly to the chosen device (48 kHz float stereo).
// Usage:
//   capture_test                               (list devices)
//   capture_test <index|name-substring> [sec] [out.wav]

#import <Foundation/Foundation.h>
#import <AudioToolbox/AudioToolbox.h>
#import <CoreAudio/CoreAudio.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <math.h>

static NSString *deviceName(AudioDeviceID dev) {
    CFStringRef name = NULL;
    UInt32 size = sizeof(name);
    AudioObjectPropertyAddress addr = {
        kAudioDevicePropertyDeviceNameCFString, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
    if (AudioObjectGetPropertyData(dev, &addr, 0, NULL, &size, &name) != noErr || !name) return @"?";
    return CFBridgingRelease(name);
}

static int channelCount(AudioDeviceID dev, AudioObjectPropertyScope scope) {
    AudioObjectPropertyAddress addr = {
        kAudioDevicePropertyStreamConfiguration, scope, kAudioObjectPropertyElementMain };
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(dev, &addr, 0, NULL, &size) != noErr || size == 0) return 0;
    AudioBufferList *list = malloc(size);
    if (!list) return 0;
    int channels = 0;
    if (AudioObjectGetPropertyData(dev, &addr, 0, NULL, &size, list) == noErr) {
        for (UInt32 i = 0; i < list->mNumberBuffers; i++) channels += list->mBuffers[i].mNumberChannels;
    }
    free(list);
    return channels;
}

static double nominalRate(AudioDeviceID dev) {
    Float64 rate = 0;
    UInt32 size = sizeof(rate);
    AudioObjectPropertyAddress addr = {
        kAudioDevicePropertyNominalSampleRate, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
    if (AudioObjectGetPropertyData(dev, &addr, 0, NULL, &size, &rate) != noErr) return 0;
    return rate;
}

static void printStreamFormat(AudioDeviceID dev) {
    AudioStreamBasicDescription asbd;
    UInt32 size = sizeof(asbd);
    AudioObjectPropertyAddress addr = {
        kAudioDevicePropertyStreamFormat, kAudioDevicePropertyScopeInput, kAudioObjectPropertyElementMain };
    if (AudioObjectGetPropertyData(dev, &addr, 0, NULL, &size, &asbd) == noErr) {
        printf("  input stream: %.0f Hz %u ch format=%c%c%c%c bits=%u bytesPerFrame=%u\n",
               asbd.mSampleRate, (unsigned)asbd.mChannelsPerFrame,
               (int)(asbd.mFormatID >> 24) & 0xff, (int)(asbd.mFormatID >> 16) & 0xff,
               (int)(asbd.mFormatID >> 8) & 0xff, (int)asbd.mFormatID & 0xff,
               (unsigned)asbd.mBitsPerChannel, (unsigned)asbd.mBytesPerFrame);
    } else {
        printf("  input stream: no format (%d)\n", (int)size);
    }
}

static AudioDeviceID defaultInput(void) {
    AudioDeviceID dev = kAudioObjectUnknown;
    UInt32 size = sizeof(dev);
    AudioObjectPropertyAddress addr = {
        kAudioHardwarePropertyDefaultInputDevice, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
    AudioObjectGetPropertyData(kAudioObjectSystemObject, &addr, 0, NULL, &size, &dev);
    return dev;
}

static NSArray<NSNumber *> *allDevices(void) {
    AudioObjectPropertyAddress addr = {
        kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain };
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &addr, 0, NULL, &size) != noErr) return @[];
    int count = size / sizeof(AudioDeviceID);
    AudioDeviceID *ids = malloc(size);
    NSMutableArray<NSNumber *> *result = [NSMutableArray array];
    if (ids && AudioObjectGetPropertyData(kAudioObjectSystemObject, &addr, 0, NULL, &size, ids) == noErr) {
        for (int i = 0; i < count; i++) [result addObject:@(ids[i])];
    }
    free(ids);
    return result;
}

struct CaptureCtx {
    AudioUnit unit;
    FILE *file;
    uint64_t frames;
    double sum[2];
    double sumsq[2];
    double peak[2];
    uint64_t samples[2];
};

static OSStatus inputCallback(void *inRefCon, AudioUnitRenderActionFlags *flags,
                              const AudioTimeStamp *ts, UInt32 bus, UInt32 frames, AudioBufferList *unused) {
    struct CaptureCtx *ctx = (struct CaptureCtx *)inRefCon;
    AudioBufferList abl;
    abl.mNumberBuffers = 1;
    UInt32 bytes = frames * 2 * sizeof(float);
    float *buffer = (float *)malloc(bytes);
    if (!buffer) return noErr;
    abl.mBuffers[0].mNumberChannels = 2;
    abl.mBuffers[0].mDataByteSize = bytes;
    abl.mBuffers[0].mData = buffer;
    OSStatus st = AudioUnitRender(ctx->unit, flags, ts, bus, frames, &abl);
    if (st == noErr && abl.mBuffers[0].mData) {
        const float *f = (const float *)abl.mBuffers[0].mData;
        for (UInt32 i = 0; i < frames; i++) {
            for (int ch = 0; ch < 2; ch++) {
                double s = f[i * 2 + ch];
                ctx->sum[ch] += s;
                ctx->sumsq[ch] += s * s;
                double a = fabs(s);
                if (a > ctx->peak[ch]) ctx->peak[ch] = a;
                ctx->samples[ch]++;
            }
            ctx->frames++;
        }
        if (ctx->file) fwrite(buffer, 1, frames * 2 * sizeof(float), ctx->file);
    }
    free(buffer);
    return st;
}

static void writeWavHeader(FILE *f, double rate) {
    uint16_t fmt = 3, ch = 2, align = 8, bits = 32, block = 16;
    uint32_t byteRate = (uint32_t)(rate * 8);
    uint32_t zero = 0;
    fwrite("RIFF", 1, 4, f); fwrite(&zero, 4, 1, f); fwrite("WAVE", 1, 4, f);
    fwrite("fmt ", 1, 4, f); fwrite(&block, 4, 1, f);
    fwrite(&fmt, 2, 1, f); fwrite(&ch, 2, 1, f);
    fwrite(&byteRate, 4, 1, f); fwrite(&align, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&zero, 4, 1, f);
}

static void finishWav(FILE *f) {
    long dataEnd = ftell(f);
    uint32_t dataSize = (uint32_t)(dataEnd - 44);
    uint32_t riffSize = (uint32_t)(dataEnd - 8);
    fseek(f, 4, SEEK_SET); fwrite(&riffSize, 4, 1, f);
    fseek(f, 40, SEEK_SET); fwrite(&dataSize, 4, 1, f);
    fclose(f);
}

int main(int argc, const char *argv[]) {
    @autoreleasepool {
        AudioDeviceID def = defaultInput();
        NSArray<NSNumber *> *devices = allDevices();
        printf("Input devices:\n");
        int inputIndex = 0;
        for (NSNumber *n in devices) {
            AudioDeviceID dev = n.unsignedIntValue;
            int in = channelCount(dev, kAudioDevicePropertyScopeInput);
            int out = channelCount(dev, kAudioDevicePropertyScopeOutput);
            NSString *name = deviceName(dev);
            if (in > 0) {
                printf("  [%d] id=%u %-40s %d in %d out %.0f Hz%s\n",
                       inputIndex, (unsigned)dev, name.UTF8String, in, out, nominalRate(dev),
                       dev == def ? " (default input)" : "");
                inputIndex++;
            } else {
                printf("      id=%u %-40s %d out\n", (unsigned)dev, name.UTF8String, out);
            }
        }
        if (argc < 2) return 0;

        NSString *selector = [NSString stringWithUTF8String:argv[1]];
        double seconds = argc >= 3 ? atof(argv[2]) : 5.0;
        if (seconds <= 0 || seconds > 120) seconds = 5.0;
        NSString *outputPath = argc >= 4 ? [NSString stringWithUTF8String:argv[3]] : @"mic_capture.wav";

        AudioDeviceID chosen = kAudioObjectUnknown;
        int index = 0;
        int wanted = selector.intValue;
        BOOL numeric = selector.length > 0 && [[NSCharacterSet decimalDigitCharacterSet] characterIsMember:[selector characterAtIndex:0]];
        for (NSNumber *n in devices) {
            AudioDeviceID dev = n.unsignedIntValue;
            if (channelCount(dev, kAudioDevicePropertyScopeInput) <= 0) continue;
            NSString *name = deviceName(dev);
            if ((numeric && index == wanted) || (!numeric && [name localizedCaseInsensitiveContainsString:selector])) {
                chosen = dev;
                break;
            }
            index++;
        }
        if (chosen == kAudioObjectUnknown) {
            fprintf(stderr, "No input device matches '%s'\n", selector.UTF8String);
            return 1;
        }
        NSString *chosenName = deviceName(chosen);
        printf("Selected [%s] id=%u nominal %.0f Hz\n", chosenName.UTF8String, (unsigned)chosen, nominalRate(chosen));
        printStreamFormat(chosen);

        AudioComponentDescription desc = {
            kAudioUnitType_Output, kAudioUnitSubType_HALOutput, kAudioUnitManufacturer_Apple, 0, 0 };
        AudioComponent comp = AudioComponentFindNext(NULL, &desc);
        if (!comp) { fprintf(stderr, "HALOutput AudioUnit not found\n"); return 1; }
        AudioUnit unit = NULL;
        OSStatus st = AudioComponentInstanceNew(comp, &unit);
        if (st != noErr) { fprintf(stderr, "AudioComponentInstanceNew: %d\n", (int)st); return 1; }

        UInt32 one = 1, zero = 0;
        AudioUnitSetProperty(unit, kAudioOutputUnitProperty_EnableIO, kAudioUnitScope_Input, 1, &one, sizeof(one));
        AudioUnitSetProperty(unit, kAudioOutputUnitProperty_EnableIO, kAudioUnitScope_Output, 0, &zero, sizeof(zero));
        st = AudioUnitSetProperty(unit, kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0, &chosen, sizeof(chosen));
        if (st != noErr) { fprintf(stderr, "Set CurrentDevice: %d\n", (int)st); AudioComponentInstanceDispose(unit); return 1; }

        AudioStreamBasicDescription asbd = {};
        asbd.mSampleRate = 48000.0;
        asbd.mFormatID = kAudioFormatLinearPCM;
        asbd.mFormatFlags = kAudioFormatFlagsNativeFloatPacked;
        asbd.mBytesPerPacket = 8;
        asbd.mFramesPerPacket = 1;
        asbd.mBytesPerFrame = 8;
        asbd.mChannelsPerFrame = 2;
        asbd.mBitsPerChannel = 32;
        st = AudioUnitSetProperty(unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Output, 1, &asbd, sizeof(asbd));
        if (st != noErr) { fprintf(stderr, "Set StreamFormat 48k: %d\n", (int)st); AudioComponentInstanceDispose(unit); return 1; }

        printf("Recording %.1f s at 48000 Hz float32 stereo -> %s\n", seconds, outputPath.UTF8String);
        FILE *file = fopen(outputPath.UTF8String, "wb");
        if (!file) { perror("fopen"); AudioComponentInstanceDispose(unit); return 1; }
        writeWavHeader(file, 48000.0);

        struct CaptureCtx ctx = {};
        ctx.unit = unit;
        ctx.file = file;
        AURenderCallbackStruct cb = { inputCallback, &ctx };
        st = AudioUnitSetProperty(unit, kAudioOutputUnitProperty_SetInputCallback, kAudioUnitScope_Global, 0, &cb, sizeof(cb));
        if (st != noErr) { fprintf(stderr, "SetInputCallback: %d\n", (int)st); finishWav(file); AudioComponentInstanceDispose(unit); return 1; }

        st = AudioUnitInitialize(unit);
        if (st != noErr) { fprintf(stderr, "AudioUnitInitialize: %d\n", (int)st); finishWav(file); AudioComponentInstanceDispose(unit); return 1; }
        st = AudioOutputUnitStart(unit);
        if (st != noErr) { fprintf(stderr, "AudioOutputUnitStart: %d\n", (int)st); finishWav(file); AudioComponentInstanceDispose(unit); return 1; }

        usleep((useconds_t)(seconds * 1000000.0));

        AudioOutputUnitStop(unit);
        AudioUnitUninitialize(unit);
        AudioComponentInstanceDispose(unit);
        finishWav(file);

        printf("Captured %llu frames (%.3f s):\n", (unsigned long long)ctx.frames, ctx.frames / 48000.0);
        for (int ch = 0; ch < 2; ch++) {
            double n = ctx.samples[ch] ? (double)ctx.samples[ch] : 1.0;
            double mean = ctx.sum[ch] / n;
            double rms = sqrt(ctx.sumsq[ch] / n);
            printf("  ch%d: mean=%+.5f rms=%.5f peak=%.5f samples=%llu\n",
                   ch, mean, rms, ctx.peak[ch], (unsigned long long)ctx.samples[ch]);
        }
        return ctx.frames > 0 ? 0 : 1;
    }
}
