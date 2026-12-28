#ifndef NVMTL_OWNED_CALLS_H
#define NVMTL_OWNED_CALLS_H

#import <Foundation/Foundation.h>
#import <objc/message.h>

typedef id (*NVMTLOwnedCall)(id, SEL) NS_RETURNS_RETAINED;
typedef id (*NVMTLOwnedSuperCallObject)(struct objc_super *, SEL, id, NSError **) NS_RETURNS_RETAINED;
typedef id (*NVMTLOwnedSuperCallTwoObjects)(struct objc_super *, SEL, id, id, NSError **) NS_RETURNS_RETAINED;
typedef id (*NVMTLOwnedSuperCallObjectInfo)(struct objc_super *, SEL, id, const void *, NSError **) NS_RETURNS_RETAINED;

#endif
