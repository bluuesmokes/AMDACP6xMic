//
//  IOAudioFamilyCompat.h
//  AMDACP6xMic
//
//  Force-included when building the embedded IOAudioFamily sources and the driver.
//  Maps newer kernel allocation APIs to IOMalloc/IOMallocZero/IOFree, and gives
//  every embedded IOAudioFamily class its own name so macOS's IOAudioFamily can
//  still register and load (the kernel refuses duplicate class names).
//
//  The rename macros are derived from IOAudioHDA (GPL-3.0, chris1111).
//

#ifndef AMDACP6xMic_IOAudioFamilyCompat_h
#define AMDACP6xMic_IOAudioFamilyCompat_h

#ifndef __ASSERT_MACROS_DEFINE_VERSIONS_WITHOUT_UNDERSCORES
#define __ASSERT_MACROS_DEFINE_VERSIONS_WITHOUT_UNDERSCORES 1
#endif
#include <IOKit/IOLib.h>
#include <AssertMacros.h>

#ifndef IOMallocType
#define IOMallocType(type)          ((type *)IOMallocZero(sizeof(type)))
#endif
#ifndef IOFreeType
#define IOFreeType(ptr, type)       IOFree((ptr), sizeof(type))
#endif
#ifndef IOMallocData
#define IOMallocData(size)          IOMalloc(size)
#endif
#ifndef IOMallocZeroData
#define IOMallocZeroData(size)      IOMallocZero(size)
#endif
#ifndef IOFreeData
#define IOFreeData(ptr, size)       IOFree((ptr), (size))
#endif
#ifndef IONewData
#define IONewData(type, count)      IONew(type, count)
#endif
#ifndef IODeleteData
#define IODeleteData(ptr, type, count) IODelete(ptr, type, count)
#endif

#define IOAudioClientBufferSet         AMDACP6x_IOAudioClientBufferSet
#define IOAudioControl                 AMDACP6x_IOAudioControl
#define IOAudioControlUserClient       AMDACP6x_IOAudioControlUserClient
#define IOAudioDevice                  AMDACP6x_IOAudioDevice
#define IOAudioEngine                  AMDACP6x_IOAudioEngine
#define IOAudioEngineEntry             AMDACP6x_IOAudioEngineEntry
#define IOAudioEngineUserClient        AMDACP6x_IOAudioEngineUserClient
#define IOAudioLevelControl            AMDACP6x_IOAudioLevelControl
#define IOAudioPort                    AMDACP6x_IOAudioPort
#define IOAudioSelectorControl         AMDACP6x_IOAudioSelectorControl
#define IOAudioStream                  AMDACP6x_IOAudioStream
#define IOAudioTimeIntervalFilter      AMDACP6x_IOAudioTimeIntervalFilter
#define IOAudioTimeIntervalFilterFIR   AMDACP6x_IOAudioTimeIntervalFilterFIR
#define IOAudioTimeIntervalFilterIIR   AMDACP6x_IOAudioTimeIntervalFilterIIR
#define IOAudioTimerEvent              AMDACP6x_IOAudioTimerEvent
#define IOAudioToggleControl           AMDACP6x_IOAudioToggleControl

#endif
