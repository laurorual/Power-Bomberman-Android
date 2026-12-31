// SPDX-License-Identifier: MIT
// The NDK's android/surface_control.h is C++ only (references, which are pointers in the ABI): what app.c needs of it.
#pragma once
#include <android/hardware_buffer.h>
#include <android/native_window.h>
typedef struct ASurfaceControl ASurfaceControl;
typedef struct ASurfaceTransaction ASurfaceTransaction;
typedef struct ASurfaceTransactionStats ASurfaceTransactionStats;
enum { ASURFACE_TRANSACTION_VISIBILITY_SHOW = 1, ASURFACE_TRANSACTION_TRANSPARENCY_OPAQUE = 2 };
ASurfaceControl *ASurfaceControl_createFromWindow(ANativeWindow *parent, const char *name);
void ASurfaceControl_release(ASurfaceControl *);
ASurfaceTransaction *ASurfaceTransaction_create(void);
void ASurfaceTransaction_delete(ASurfaceTransaction *);
void ASurfaceTransaction_apply(ASurfaceTransaction *);
void ASurfaceTransaction_reparent(ASurfaceTransaction *, ASurfaceControl *, ASurfaceControl *parent);
void ASurfaceTransaction_setBuffer(ASurfaceTransaction *, ASurfaceControl *, AHardwareBuffer *, int acquire_fence);
void ASurfaceTransaction_setGeometry(ASurfaceTransaction *, ASurfaceControl *, const ARect *source, const ARect *dest, int32_t transform);
void ASurfaceTransaction_setBufferTransparency(ASurfaceTransaction *, ASurfaceControl *, int8_t);
void ASurfaceTransaction_setVisibility(ASurfaceTransaction *, ASurfaceControl *, int8_t);
void ASurfaceTransaction_setOnComplete(ASurfaceTransaction *, void *, void (*)(void *, ASurfaceTransactionStats *));
void ASurfaceTransactionStats_getASurfaceControls(ASurfaceTransactionStats *, ASurfaceControl ***, size_t *);
void ASurfaceTransactionStats_releaseASurfaceControls(ASurfaceControl **);
int ASurfaceTransactionStats_getPreviousReleaseFenceFd(ASurfaceTransactionStats *, ASurfaceControl *);
void ASurfaceTransaction_setDesiredPresentTime(ASurfaceTransaction *, int64_t);
int64_t ASurfaceTransactionStats_getLatchTime(ASurfaceTransactionStats *);
