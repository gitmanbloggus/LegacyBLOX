LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)
LOCAL_MODULE    := legacyblox
LOCAL_SRC_FILES := android_main.cpp ../../../ThirdParty/lua-5.1.5/onelua.c
# C_Engine (the shared engine, UI and app code)
LOCAL_C_INCLUDES := $(LOCAL_PATH)/../../..
LOCAL_CPPFLAGS  := -std=gnu++11 -frtti -fno-exceptions -ffast-math -O2 -Wno-write-strings -Wno-sign-compare
LOCAL_LDLIBS    := -lGLESv1_CM -llog -lm
include $(BUILD_SHARED_LIBRARY)
