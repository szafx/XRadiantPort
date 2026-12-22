SDK := $(shell xcrun --sdk iphoneos --show-sdk-path)
CLANG := $(shell xcrun --sdk iphoneos --find clang)
LIPO := $(shell xcrun --sdk iphoneos --find lipo)
AR := ar
VERSION := v0.3.3
TARGET := build/XRadiantPort-$(VERSION).dylib
IOS14_TARGET := build/XRadiantPort-$(VERSION)-iOS14.dylib
SOURCES := PortEntry.m antforest/AntForestManager.m antforest/StepSimulator.m antforest/DebugTool/Tool.m antforest/DebugTool/UIView+Toast.m \
	xradiant/XRPort.m xradiant/XRJSEngine.m xradiant/XRH5Bridge.m xradiant/XRConfigPanel.m xradiant/XRQjsHost.c \
	xradiant/XRCloudClient.m xradiant/XRCloudLogin.m xradiant/XRCloudCrypto.c \
	xradiant/crypto/xr_sha256.c xradiant/crypto/xr_aesgcm.c xradiant/crypto/xr_xchacha.c xradiant/crypto/xr_random.c \
	xradiant/crypto/fips202.c xradiant/crypto/curve25519-donna.c \
	xradiant/crypto/mlkem768/cbd.c xradiant/crypto/mlkem768/indcpa.c xradiant/crypto/mlkem768/kem.c \
	xradiant/crypto/mlkem768/ntt.c xradiant/crypto/mlkem768/poly.c xradiant/crypto/mlkem768/polyvec.c \
	xradiant/crypto/mlkem768/reduce.c xradiant/crypto/mlkem768/symmetric-shake.c xradiant/crypto/mlkem768/verify.c
QJS_DIR := third_party/quickjs
QJS_SOURCES := $(QJS_DIR)/quickjs.c $(QJS_DIR)/libregexp.c $(QJS_DIR)/libunicode.c $(QJS_DIR)/cutils.c $(QJS_DIR)/libbf.c
INC := -Iantforest -Iantforest/Headers/PSDJsBridge -Iantforest/Headers/PSDJsBridge/Protocol -Iantforest/DebugTool -Ixradiant -I$(QJS_DIR) \
	-Ixradiant/crypto -Ixradiant/crypto/mlkem768
QJS_DEFS := -D_GNU_SOURCE -DCONFIG_BIGNUM -DCONFIG_VERSION='"2024-02-14"' -O2 -w
FRAMEWORKS := -framework Foundation -framework UIKit -framework QuartzCore -framework CoreGraphics -framework WebKit

QJS_ARCHES := arm64-ios15 arm64e-ios15 arm64-ios14 arm64e-ios14

.PHONY: all clean test ios14

all: $(TARGET) $(IOS14_TARGET)

test:
	sh tests/check_water_gift_recheck.sh
	sh tests/check_reward_patrol_paths.sh
	sh tests/check_ocean_task_paths.sh
	sh tests/check_manor_automation_paths.sh
	sh tests/check_farm_task_paths.sh
	sh tests/check_auto_revive_paths.sh
	sh tests/check_xr_runtime.sh

build/qjs-arm64-ios15.a: $(QJS_SOURCES)
	@mkdir -p build/qjs-arm64-ios15
	for f in $(QJS_SOURCES); do $(CLANG) -target arm64-apple-ios15.0 -isysroot $(SDK) $(QJS_DEFS) -c $$f -o build/qjs-arm64-ios15/$$(basename $$f .c).o || exit 1; done
	$(AR) rcs $@ build/qjs-arm64-ios15/*.o

build/qjs-arm64e-ios15.a: $(QJS_SOURCES)
	@mkdir -p build/qjs-arm64e-ios15
	for f in $(QJS_SOURCES); do $(CLANG) -target arm64e-apple-ios15.0 -isysroot $(SDK) $(QJS_DEFS) -c $$f -o build/qjs-arm64e-ios15/$$(basename $$f .c).o || exit 1; done
	$(AR) rcs $@ build/qjs-arm64e-ios15/*.o

build/qjs-arm64-ios14.a: $(QJS_SOURCES)
	@mkdir -p build/qjs-arm64-ios14
	for f in $(QJS_SOURCES); do $(CLANG) -target arm64-apple-ios14.0 -isysroot $(SDK) $(QJS_DEFS) -c $$f -o build/qjs-arm64-ios14/$$(basename $$f .c).o || exit 1; done
	$(AR) rcs $@ build/qjs-arm64-ios14/*.o

build/qjs-arm64e-ios14.a: $(QJS_SOURCES)
	@mkdir -p build/qjs-arm64e-ios14
	for f in $(QJS_SOURCES); do $(CLANG) -target arm64e-apple-ios14.0 -isysroot $(SDK) $(QJS_DEFS) -c $$f -o build/qjs-arm64e-ios14/$$(basename $$f .c).o || exit 1; done
	$(AR) rcs $@ build/qjs-arm64e-ios14/*.o

$(TARGET): $(SOURCES) build/qjs-arm64-ios15.a build/qjs-arm64e-ios15.a
	@mkdir -p build
	$(CLANG) -target arm64-apple-ios15.0 -isysroot $(SDK) -fobjc-arc -dynamiclib $(SOURCES) $(INC) $(FRAMEWORKS) build/qjs-arm64-ios15.a -o build/XRadiantPort-arm64-ios15.dylib
	$(CLANG) -target arm64e-apple-ios15.0 -isysroot $(SDK) -fobjc-arc -dynamiclib $(SOURCES) $(INC) $(FRAMEWORKS) build/qjs-arm64e-ios15.a -o build/XRadiantPort-arm64e-ios15.dylib
	$(LIPO) -create build/XRadiantPort-arm64-ios15.dylib build/XRadiantPort-arm64e-ios15.dylib -output $@
	rm -f build/XRadiantPort-arm64-ios15.dylib build/XRadiantPort-arm64e-ios15.dylib

$(IOS14_TARGET): $(SOURCES) build/qjs-arm64-ios14.a build/qjs-arm64e-ios14.a
	@mkdir -p build
	$(CLANG) -target arm64-apple-ios14.0 -isysroot $(SDK) -fobjc-arc -dynamiclib $(SOURCES) $(INC) $(FRAMEWORKS) build/qjs-arm64-ios14.a -o build/XRadiantPort-arm64-ios14.dylib
	$(CLANG) -target arm64e-apple-ios14.0 -isysroot $(SDK) -fobjc-arc -dynamiclib $(SOURCES) $(INC) $(FRAMEWORKS) build/qjs-arm64e-ios14.a -o build/XRadiantPort-arm64e-ios14.dylib
	$(LIPO) -create build/XRadiantPort-arm64-ios14.dylib build/XRadiantPort-arm64e-ios14.dylib -output $@
	rm -f build/XRadiantPort-arm64-ios14.dylib build/XRadiantPort-arm64e-ios14.dylib

clean:
	rm -rf build
