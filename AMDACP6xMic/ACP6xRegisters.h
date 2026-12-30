//
//  ACP6xRegisters.h
//  AMDACP6xMic
//
//  Ported from Linux sound/soc/amd/yc/acp6x_chip_offset_byte.h and acp6x.h
//  (GPL-2.0-or-later). Offsets are BAR0-relative: Linux uses
//  (linux_offset - ACP6x_PHY_BASE_ADDRESS 0x1240000) because BAR0 starts there.
//

#ifndef AMDACP6xMic_ACP6xRegisters_h
#define AMDACP6xMic_ACP6xRegisters_h

namespace acp6x {

// ACP_CLKRST
constexpr UInt32 kSoftReset         = 0x1000;
constexpr UInt32 kControl           = 0x1004;
constexpr UInt32 kPgfsmControl      = 0x1024;
constexpr UInt32 kPgfsmStatus       = 0x1028;
constexpr UInt32 kClkmuxSel         = 0x102C;

// ACP_AON
constexpr UInt32 kPinConfig         = 0x1440;

// ACP_P1_MISC
constexpr UInt32 kExternalIntrEnb   = 0x1A00;
constexpr UInt32 kExternalIntrCntl  = 0x1A04;
constexpr UInt32 kExternalIntrStat  = 0x1A0C;

// ACP_AXI2AXIATU
constexpr UInt32 kAtuPageSizeGrp1   = 0x0C00;
constexpr UInt32 kAtuBaseAddrGrp1   = 0x0C04;
constexpr UInt32 kAtuCtrl           = 0x0C40;

// ACP_WOV
constexpr UInt32 kPdmEnable         = 0x2C04;
constexpr UInt32 kPdmDmaEnable      = 0x2C08;
constexpr UInt32 kRxRingBufAddr     = 0x2C0C;
constexpr UInt32 kRxRingBufSize     = 0x2C10;
constexpr UInt32 kRxLinearPosHigh   = 0x2C18;
constexpr UInt32 kRxLinearPosLow    = 0x2C1C;
constexpr UInt32 kRxIntrWatermark   = 0x2C20;
constexpr UInt32 kPdmFifoFlush      = 0x2C24;
constexpr UInt32 kPdmNoOfChannels   = 0x2C28;
constexpr UInt32 kPdmDecimation     = 0x2C2C;
constexpr UInt32 kMiscCtrl          = 0x2C5C;
constexpr UInt32 kClkCtrl           = 0x2C60;

// ACP_SCRATCH (PTE window for the ATU, 8 dwords per 4K page)
constexpr UInt32 kScratchReg0       = 0x10000;

constexpr UInt32 kSoftResetDoneMask = 0x00010001;
constexpr UInt32 kPgfsmStatusMask   = 0x3;
constexpr UInt32 kPowerOnInProgress = 0x1;

constexpr UInt32 kRingBytes         = 32768;
constexpr UInt32 kPageSize          = 4096;
constexpr UInt32 kRingPages         = kRingBytes / kPageSize;
constexpr UInt32 kRingWindow        = 0x4000000;
constexpr UInt32 kPteTableOffset    = 0x03800000;
constexpr UInt32 kPageSizeEnable4K  = 0x2;
constexpr UInt32 kWatermarkBytes    = 8192;

constexpr UInt32 kChannels          = 2;
constexpr UInt32 kFrameBytes        = kChannels * 4;
constexpr UInt32 kFrames            = kRingBytes / kFrameBytes;
constexpr UInt32 kSampleRate        = 48000;
constexpr UInt32 kPeriodFrames      = kWatermarkBytes / kFrameBytes;

constexpr UInt32 kPdmClkFreqMask    = 0x7;
constexpr UInt32 kPdmGain           = 0x3;
constexpr UInt32 kPdmGainShift      = 0x3;
constexpr UInt32 kPdmGainMask       = 0x3 << kPdmGainShift;
constexpr UInt32 kPdmDecimationVal  = 0x2;
constexpr UInt32 kPdmDmaEnStatus    = 0x2;
constexpr UInt32 kCounterLimit      = 20000;
constexpr UInt32 kDelayUs           = 5;

constexpr UInt32 kInputSampleOffset = 512;

} // namespace acp6x

#endif
