//
//  AMDACP6xAudioDevice.cpp
//  AMDACP6xMic
//
//  ACP6x register sequence ported from Linux sound/soc/amd/yc/pci-acp6x.c and
//  acp6x-pdm-dma.c (GPL-2.0-or-later). Embedded IOAudioFamily graft pattern
//  derived from IOAudioHDA (GPL-3.0, chris1111).
//

#include "AMDACP6xAudioDevice.hpp"
#include "AMDACP6xAudioEngine.hpp"
#include "ACP6xRegisters.h"

#include "IOAudioStream.h"
#include "IOAudioPort.h"
#include "IOAudioControl.h"
#include "IOAudioEngineUserClient.h"
#include "IOAudioControlUserClient.h"

#include <IOKit/IOLib.h>
#include <kern/clock.h>

#define super IOAudioDevice
OSDefineMetaClassAndStructors(AMDACP6xAudioDevice, IOAudioDevice)

#define LOG(fmt, ...) IOLog("AMDACP6xMic: " fmt "\n", ##__VA_ARGS__)

namespace {

constexpr UInt16 kAcpVendor = 0x1022;
constexpr UInt16 kAcpDevice = 0x15E2;

} // namespace

void AMDACP6xAudioDevice::setMicState(const char *state) {
    setProperty("AMDACP6xState", state);
}

IOService *AMDACP6xAudioDevice::probe(IOService *provider, SInt32 *score) {
    IOPCIDevice *pci = OSDynamicCast(IOPCIDevice, provider);
    if (!pci) return nullptr;

    UInt16 vendor = pci->configRead16(kIOPCIConfigVendorID);
    UInt16 device = pci->configRead16(kIOPCIConfigDeviceID);
    UInt8 revision = pci->configRead8(kIOPCIConfigRevisionID);

    if (vendor != kAcpVendor || device != kAcpDevice) return nullptr;
    if (revision != 0x60 && revision != 0x6f && revision != 0x62) {
        LOG("unsupported ACP revision 0x%02x", revision);
        return nullptr;
    }
    LOG("found ACP %04x:%04x revision 0x%02x", vendor, device, revision);
    return super::probe(provider, score);
}

bool AMDACP6xAudioDevice::initHardware(IOService *provider) {
    if (!super::initHardware(provider)) return false;

    pciDevice = OSDynamicCast(IOPCIDevice, provider);
    if (!pciDevice) {
        LOG("provider is not a PCI device");
        return false;
    }
    pciDevice->retain();

    pciRevision = pciDevice->configRead8(kIOPCIConfigRevisionID);
    setProperty("ACPPciRevision", static_cast<unsigned long long>(pciRevision), 32);

    setDeviceName("AMD ACP6x Digital Microphone");
    setDeviceShortName("ACP6x DMIC");
    setManufacturerName("AMD");
    setDeviceTransportType(kIOAudioDeviceTransportTypePCI);
    setDeviceCanBeDefault(kIOAudioDeviceCanBeDefaultInput);

    // On macOS 11+ IOAudioFamily lives in the System kernel collection, so an
    // injected kext cannot link it directly. Stay idle until macOS's own
    // IOAudioFamily is in memory, graft our embedded classes onto it, then start.
    if (!startFamilyWait()) {
        setMicState("family-wait-failed");
        return true;
    }
    setMicState("waiting-for-ioaudiofamily");
    return true;
}

bool AMDACP6xAudioDevice::startFamilyWait() {
    familyLoadCall = thread_call_allocate(requestFamilyLoad, this);
    familyTimer = IOTimerEventSource::timerEventSource(this, familyTimerFired);
    if (!familyTimer || !getWorkLoop() ||
        getWorkLoop()->addEventSource(familyTimer) != kIOReturnSuccess) {
        LOG("cannot create the IOAudioFamily timer");
        OSSafeReleaseNULL(familyTimer);
        return false;
    }
    LOG("waiting for macOS IOAudioFamily");
    familyTimer->setTimeoutMS(1000);
    return true;
}

void AMDACP6xAudioDevice::requestFamilyLoad(thread_call_param_t owner, thread_call_param_t) {
    AMDACP6xAudioDevice *self = static_cast<AMDACP6xAudioDevice *>(owner);
    OSReturn result = OSKextLoadKextWithIdentifier("com.apple.iokit.IOAudioFamily");
    if (result != self->familyLoadResult) {
        LOG("load request for com.apple.iokit.IOAudioFamily: 0x%x", result);
    }
    self->familyLoadResult = result;
    self->release();
}

void AMDACP6xAudioDevice::familyTimerFired(OSObject *owner, IOTimerEventSource *sender) {
    AMDACP6xAudioDevice *self = OSDynamicCast(AMDACP6xAudioDevice, owner);
    if (!self) return;
    self->familyWaitTicks++;

    int graft = self->graftAppleFamily();
    if (graft > 0) {
        self->grafted = true;
        self->setProperty("AMDACP6xFamily", "macOS IOAudioFamily (grafted)");
        if (!self->startHardware()) {
            self->setMicState("hardware-failed");
            return;
        }
        if (!self->createAudioEngine()) {
            self->setMicState("engine-failed");
            return;
        }
        self->setMicState("ready");
        return;
    }
    if (graft < 0) {
        self->setProperty("AMDACP6xFamily", "graft refused");
        self->setMicState("graft-failed");
        return;
    }

    if (self->familyLoadCall && self->familyWaitTicks >= self->familyNextRequest) {
        self->familyNextRequest = self->familyWaitTicks +
            (self->familyLoadResult == kOSKextReturnDeferred || self->familyWaitTicks == 2 ? 60u : 30u);
        self->retain();
        if (thread_call_enter(self->familyLoadCall)) self->release();
    }
    if (self->familyWaitTicks % 60 == 0) {
        LOG("still waiting for macOS IOAudioFamily (%u s)", self->familyWaitTicks);
    }
    sender->setTimeoutMS(1000);
}

int AMDACP6xAudioDevice::graftAppleFamily() {
    static const char *const appleNames[] = {
        "IOAudioDevice", "IOAudioEngine", "IOAudioStream", "IOAudioPort", "IOAudioControl",
        "IOAudioEngineUserClient", "IOAudioControlUserClient",
    };
    const OSMetaClass *const ours[7] = {
        IOAudioDevice::metaClass, IOAudioEngine::metaClass, IOAudioStream::metaClass,
        IOAudioPort::metaClass, IOAudioControl::metaClass,
        IOAudioEngineUserClient::metaClass, IOAudioControlUserClient::metaClass,
    };
    constexpr size_t count = 7;
    static_assert(sizeof(appleNames) / sizeof(appleNames[0]) == count, "graft tables differ");
    const OSMetaClass *apple[count] {};

    for (size_t i = 0; i < count; i++) {
        const OSSymbol *name = OSSymbol::withCString(appleNames[i]);
        if (!name) return 0;
        apple[i] = OSMetaClass::getMetaClassWithName(name);
        name->release();
        if (!apple[i]) return 0;
    }

    static volatile UInt32 sGraftBusy = 0;
    static bool sGrafted = false;
    if (!OSCompareAndSwap(0, 1, &sGraftBusy)) return 0;
    if (sGrafted) {
        OSCompareAndSwap(1, 0, &sGraftBusy);
        return 1;
    }

    const OSMetaClass **links[count] {};
    for (size_t i = 0; i < count; i++) {
        if (apple[i] == ours[i] || apple[i]->getSuperClass() != ours[i]->getSuperClass()) {
            LOG("graft refused: %s does not have the expected parent class", appleNames[i]);
            OSCompareAndSwap(1, 0, &sGraftBusy);
            return -1;
        }
        links[i] = reinterpret_cast<const OSMetaClass **>(
            reinterpret_cast<uintptr_t>(ours[i]) + 2 * sizeof(void *));
        if (*links[i] != ours[i]->getSuperClass()) {
            LOG("graft refused: unexpected OSMetaClass layout");
            OSCompareAndSwap(1, 0, &sGraftBusy);
            return -1;
        }
    }

    for (size_t i = 0; i < count; i++) {
        if (ours[i]->getInstanceCount() > 0) apple[i]->instanceConstructed();
        *links[i] = apple[i];
    }
    sGrafted = true;
    OSCompareAndSwap(1, 0, &sGraftBusy);
    LOG("grafted onto macOS IOAudioFamily after %u s", familyWaitTicks);
    return 1;
}

UInt32 AMDACP6xAudioDevice::readReg(UInt32 offset) const {
    if (!bar) return 0;
    return *(const volatile UInt32 *)(bar + offset);
}

void AMDACP6xAudioDevice::writeReg(UInt32 offset, UInt32 value) {
    if (!bar) return;
    *(volatile UInt32 *)(bar + offset) = value;
}

UInt64 AMDACP6xAudioDevice::linearByteCount() const {
    UInt32 high1, low, high2;
    do {
        high1 = readReg(acp6x::kRxLinearPosHigh);
        low = readReg(acp6x::kRxLinearPosLow);
        high2 = readReg(acp6x::kRxLinearPosHigh);
    } while (high1 != high2);
    return (static_cast<UInt64>(high2) << 32) | low;
}

UInt8 *AMDACP6xAudioDevice::ringBytesPtr() const {
    return ringDesc ? static_cast<UInt8 *>(ringDesc->getBytesNoCopy()) : nullptr;
}

UInt32 AMDACP6xAudioDevice::ringBytes() const {
    return acp6x::kRingBytes;
}

void AMDACP6xAudioDevice::clearRing() {
    UInt8 *buffer = ringBytesPtr();
    if (buffer) bzero(buffer, acp6x::kRingBytes);
}

bool AMDACP6xAudioDevice::configureDma() {
    if (!ringDesc) return false;

    writeReg(acp6x::kAtuBaseAddrGrp1, acp6x::kPteTableOffset | (1u << 31));
    writeReg(acp6x::kAtuPageSizeGrp1, acp6x::kPageSizeEnable4K);

    for (UInt32 page = 0; page < acp6x::kRingPages; page++) {
        IOByteCount segmentLength = 0;
        addr64_t address = ringDesc->getPhysicalSegment(
            static_cast<IOByteCount>(page) * acp6x::kPageSize, &segmentLength);
        if (!address || !segmentLength) {
            LOG("no physical segment for ring page %u", page);
            return false;
        }
        if (page == 0) ringPhys = address;

        UInt32 low = static_cast<UInt32>(address);
        UInt32 high = static_cast<UInt32>(address >> 32) | (1u << 31);
        writeReg(acp6x::kScratchReg0 + page * 8, low);
        writeReg(acp6x::kScratchReg0 + page * 8 + 4, high);

        if (page == 0 || page == acp6x::kRingPages - 1) {
            LOG("PTE[%u] phys=0x%llx", page, static_cast<unsigned long long>(address));
        }
    }
    return true;
}

IOReturn AMDACP6xAudioDevice::acpPowerOn() {
    UInt32 val = readReg(acp6x::kPgfsmStatus);
    if (val == 0) return kIOReturnSuccess;

    if ((val & acp6x::kPgfsmStatusMask) != acp6x::kPowerOnInProgress) {
        writeReg(acp6x::kPgfsmControl, 1);
    }
    for (UInt32 timeout = 0; timeout < 500; timeout++) {
        if (readReg(acp6x::kPgfsmStatus) == 0) return kIOReturnSuccess;
        IODelay(1);
    }
    return kIOReturnTimeout;
}

IOReturn AMDACP6xAudioDevice::acpReset() {
    writeReg(acp6x::kSoftReset, 1);
    UInt32 val = 0;
    UInt32 timeout = 0;
    while (++timeout < 500) {
        val = readReg(acp6x::kSoftReset);
        if (val & acp6x::kSoftResetDoneMask) break;
    }
    writeReg(acp6x::kSoftReset, 0);
    timeout = 0;
    while (++timeout < 500) {
        val = readReg(acp6x::kSoftReset);
        if (val == 0) return kIOReturnSuccess;
    }
    return kIOReturnTimeout;
}

IOReturn AMDACP6xAudioDevice::acpInit() {
    IOReturn result = acpPowerOn();
    if (result != kIOReturnSuccess) {
        LOG("ACP power on failed: 0x%x", result);
        return result;
    }
    writeReg(acp6x::kControl, 1);
    result = acpReset();
    if (result != kIOReturnSuccess) {
        LOG("ACP reset failed: 0x%x", result);
        return result;
    }
    writeReg(acp6x::kClkmuxSel, 3);

    // Polling mode: keep ACP external interrupts off.
    writeReg(acp6x::kExternalIntrStat, 0xFFFFFFFF);
    writeReg(acp6x::kExternalIntrCntl, 0);
    writeReg(acp6x::kExternalIntrEnb, 0);
    return kIOReturnSuccess;
}

IOReturn AMDACP6xAudioDevice::acpDeinit() {
    writeReg(acp6x::kExternalIntrStat, 0xFFFFFFFF);
    writeReg(acp6x::kExternalIntrCntl, 0);
    writeReg(acp6x::kExternalIntrEnb, 0);

    IOReturn result = acpReset();
    if (result != kIOReturnSuccess) {
        LOG("ACP de-init reset failed: 0x%x", result);
        return result;
    }
    writeReg(acp6x::kClkmuxSel, 0);
    writeReg(acp6x::kControl, 0);
    return kIOReturnSuccess;
}

IOReturn AMDACP6xAudioDevice::startPdm() {
    if (!hardwareStarted) return kIOReturnNotReady;
    if (!configureDma()) return kIOReturnError;

    writeReg(acp6x::kRxRingBufAddr, acp6x::kRingWindow);
    writeReg(acp6x::kRxRingBufSize, acp6x::kRingBytes);
    writeReg(acp6x::kRxIntrWatermark, acp6x::kWatermarkBytes);
    writeReg(acp6x::kAtuCtrl, 1);

    writeReg(acp6x::kPdmNoOfChannels, 0);
    writeReg(acp6x::kPdmDecimation, acp6x::kPdmDecimationVal);

    writeReg(acp6x::kClkCtrl, acp6x::kPdmClkFreqMask);
    UInt32 misc = readReg(acp6x::kMiscCtrl);
    misc = (misc & ~acp6x::kPdmGainMask) | (acp6x::kPdmGain << acp6x::kPdmGainShift);
    writeReg(acp6x::kMiscCtrl, misc);

    writeReg(acp6x::kPdmEnable, 1);
    writeReg(acp6x::kPdmDmaEnable, 1);

    bool enabled = false;
    for (UInt32 timeout = 0; timeout < acp6x::kCounterLimit; timeout++) {
        if ((readReg(acp6x::kPdmDmaEnable) & acp6x::kPdmDmaEnStatus) == acp6x::kPdmDmaEnStatus) {
            enabled = true;
            break;
        }
        IODelay(acp6x::kDelayUs);
    }
    if (!enabled) {
        LOG("PDM DMA enable timed out: PDM_ENABLE=0x%08x DMA_ENABLE=0x%08x",
            readReg(acp6x::kPdmEnable), readReg(acp6x::kPdmDmaEnable));
        return kIOReturnTimeout;
    }

    LOG("PDM started: PDM_ENABLE=0x%08x DMA_ENABLE=0x%08x pos=%llu",
        readReg(acp6x::kPdmEnable), readReg(acp6x::kPdmDmaEnable),
        static_cast<unsigned long long>(linearByteCount()));
    return kIOReturnSuccess;
}

IOReturn AMDACP6xAudioDevice::stopPdm() {
    IOReturn result = kIOReturnSuccess;

    if ((readReg(acp6x::kPdmDmaEnable) & 0x1) != 0) {
        writeReg(acp6x::kPdmDmaEnable, 0x2);
        bool stopped = false;
        for (UInt32 timeout = 0; timeout < acp6x::kCounterLimit; timeout++) {
            if ((readReg(acp6x::kPdmDmaEnable) & 0x2) == 0) {
                stopped = true;
                break;
            }
            IODelay(acp6x::kDelayUs);
        }
        if (!stopped) {
            LOG("PDM DMA disable timed out: DMA_ENABLE=0x%08x", readReg(acp6x::kPdmDmaEnable));
            result = kIOReturnTimeout;
        }
    }
    if (readReg(acp6x::kPdmEnable) == 1) {
        writeReg(acp6x::kPdmEnable, 0);
    }
    writeReg(acp6x::kPdmFifoFlush, 1);
    return result;
}

bool AMDACP6xAudioDevice::startHardware() {
    pciRevision = pciDevice->configRead8(kIOPCIConfigRevisionID);
    LOG("starting ACP hardware, revision 0x%02x", pciRevision);

    pciDevice->setMemoryEnable(true);
    pciDevice->setBusMasterEnable(true);

    barMap = pciDevice->mapDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0);
    if (!barMap) {
        LOG("cannot map ACP BAR0");
        return false;
    }
    bar = reinterpret_cast<volatile UInt8 *>(barMap->getVirtualAddress());
    if (!bar) {
        LOG("ACP BAR0 virtual address is null");
        return false;
    }
    LOG("ACP BAR0 mapped at %p length 0x%llx, BAR low dword 0x%08x",
        reinterpret_cast<const void *>(reinterpret_cast<uintptr_t>(bar)),
        static_cast<unsigned long long>(barMap->getLength()),
        pciDevice->configRead32(kIOPCIConfigBaseAddress0));

    ringDesc = IOBufferMemoryDescriptor::inTaskWithOptions(
        kernel_task, kIODirectionIn, acp6x::kRingBytes, PAGE_SIZE);
    if (!ringDesc) {
        LOG("cannot allocate %u byte PDM ring", acp6x::kRingBytes);
        return false;
    }
    if (ringDesc->prepare(kIODirectionIn) != kIOReturnSuccess) {
        LOG("cannot prepare PDM ring");
        return false;
    }
    dmaPrepared = true;
    clearRing();
    LOG("PDM ring allocated: va=%p phys=0x%llx",
        ringDesc->getBytesNoCopy(),
        static_cast<unsigned long long>(ringDesc->getPhysicalSegment(0, nullptr)));

    pgfsmStatus = readReg(acp6x::kPgfsmStatus);
    IOReturn result = acpInit();
    if (result != kIOReturnSuccess) {
        LOG("ACP init failed: 0x%x", result);
        return false;
    }

    pinConfig = readReg(acp6x::kPinConfig);
    setProperty("ACPPinConfig", static_cast<unsigned long long>(pinConfig), 32);
    setProperty("ACPInitialPgfsmStatus", static_cast<unsigned long long>(pgfsmStatus), 32);
    setProperty("ACPFinalPgfsmStatus", static_cast<unsigned long long>(readReg(acp6x::kPgfsmStatus)), 32);
    setProperty("PDMRingVaAligned",
        static_cast<unsigned long long>((reinterpret_cast<uintptr_t>(ringDesc->getBytesNoCopy()) & (PAGE_SIZE - 1)) == 0), 32);
    setProperty("PDMRingVa", static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(ringDesc->getBytesNoCopy())), 64);
    LOG("ACP init done: initial PGFSM=0x%08x PIN_CONFIG=0x%x (%u)", pgfsmStatus, pinConfig, pinConfig);

    if (!configureDma()) return false;

    hardwareStarted = true;
    return true;
}

bool AMDACP6xAudioDevice::createAudioEngine() {
    AMDACP6xAudioEngine *engine = new AMDACP6xAudioEngine;
    if (!engine) return false;
    if (!engine->initWithDevice(this)) {
        engine->release();
        return false;
    }
    IOReturn result = activateAudioEngine(engine);
    engine->release();
    if (result != kIOReturnSuccess) {
        LOG("activateAudioEngine failed: 0x%x", result);
        return false;
    }
    LOG("audio engine activated");
    return true;
}

void AMDACP6xAudioDevice::stop(IOService *provider) {
    if (familyTimer) {
        familyTimer->cancelTimeout();
        if (getWorkLoop()) getWorkLoop()->removeEventSource(familyTimer);
    }

    super::stop(provider);

    if (hardwareStarted && bar) {
        stopPdm();
        acpDeinit();
        hardwareStarted = false;
    }
}

void AMDACP6xAudioDevice::free() {
    if (familyLoadCall) {
        if (thread_call_cancel(familyLoadCall)) release();
        thread_call_free(familyLoadCall);
        familyLoadCall = nullptr;
    }
    OSSafeReleaseNULL(familyTimer);

    if (ringDesc) {
        if (dmaPrepared) {
            ringDesc->complete(kIODirectionIn);
            dmaPrepared = false;
        }
        ringDesc->release();
        ringDesc = nullptr;
    }
    if (barMap) {
        barMap->release();
        barMap = nullptr;
    }
    if (pciDevice) {
        pciDevice->release();
        pciDevice = nullptr;
    }
    super::free();
}

IOReturn AMDACP6xAudioDevice::performPowerStateChange(IOAudioDevicePowerState oldPowerState,
                                                     IOAudioDevicePowerState newPowerState,
                                                     UInt32 *microsecondsUntilComplete) {
    if (hardwareStarted && bar) {
        if (newPowerState == kIOAudioDeviceSleep) {
            acpDeinit();
        } else if (oldPowerState == kIOAudioDeviceSleep) {
            if (acpInit() != kIOReturnSuccess) {
                LOG("ACP re-init after wake failed");
            } else if (!configureDma()) {
                LOG("ACP DMA re-config after wake failed");
            }
        }
    }
    return super::performPowerStateChange(oldPowerState, newPowerState, microsecondsUntilComplete);
}
