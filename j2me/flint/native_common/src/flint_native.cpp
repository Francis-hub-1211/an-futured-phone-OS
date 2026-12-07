#include <string.h>
#include "flint_method_info.h"
#include "flint_system_api.h"
#include "flint_class_loader.h"
#include "flint_native.h"
#include "flint_native_math.h"
#include "flint_native_class.h"
#include "flint_native_array.h"
#include "flint_native_float.h"
#include "flint_native_double.h"
#include "flint_native_object.h"
#include "flint_native_string.h"
#include "flint_native_system.h"
#include "flint_native_thread.h"
#include "flint_native_method.h"
#include "flint_native_character.h"
#include "flint_native_reflection.h"
#include "flint_native_constructor.h"
#include "flint_native_file.h"
#include "flint_native_file_descriptor.h"
#include "flint_native_file_input_stream.h"
#include "flint_native_file_output_stream.h"

#include "flint_native_rgb565_graphics.h"

/* MasstelOS host platform: LCD framebuffer, keyboard, jar services (host_board.h)
 * and the MIDP pixel/PNG bridges. */
#include "host_board.h"
#include "flint_native_pix.h"
#include "flint_native_png.h"

static const NativeClass BASE_NATIVE_CLASS_LIST[] = {
    NATIVE_CLASS("java/lang/Math",                    mathMethods),
    NATIVE_CLASS("java/lang/Class",                   classMethods),
    NATIVE_CLASS("java/lang/reflect/Array",           arrayMethods),
    NATIVE_CLASS("java/lang/Float",                   floatMethods),
    NATIVE_CLASS("java/lang/Double",                  doubleMethods),
    NATIVE_CLASS("java/lang/Object",                  objectMethods),
    NATIVE_CLASS("java/lang/String",                  stringMethods),
    NATIVE_CLASS("java/lang/AbstractStringBuilder",   builderMethods),
    NATIVE_CLASS("java/lang/System",                  systemMethods),
    NATIVE_CLASS("java/lang/Thread",                  threadMethods),
    NATIVE_CLASS("java/lang/Runtime",                 runtimeMethods),
    NATIVE_CLASS("java/lang/ref/Reference",           referenceMethods),
    NATIVE_CLASS("java/lang/Character",               characterMethods),
    NATIVE_CLASS("java/lang/reflect/Method",          methodMethods),
    NATIVE_CLASS("java/lang/reflect/Constructor",     constructorMethods),
    NATIVE_CLASS("java/io/File",                      fileMethods),
    NATIVE_CLASS("java/io/FileDescriptor",            fileDescriptorMethods),
    NATIVE_CLASS("java/io/FileInputStream",           fileInputStreamMethods),
    NATIVE_CLASS("java/io/FileOutputStream",          fileOutputStreamMethods),
    NATIVE_CLASS("jdk/internal/reflect/Reflection",   reflectionMethods),

    NATIVE_CLASS("flint/drawing/Rgb565Graphics",      rgb565GraphicsMethods),

    NATIVE_CLASS("board/Lcd",                         lcdMethods),
    NATIVE_CLASS("board/Touch",                       touchMethods),
    NATIVE_CLASS("board/Png",                         pngMethods),
    NATIVE_CLASS("board/Sys",                         sysMethods),
    NATIVE_CLASS("board/Pix",                         pixMethods),
    NATIVE_CLASS("java/lang/Throwable",               throwableMethods),
};

JNMPtr NativeClass::findNativeMethod(MethodInfo *methodInfo) {
    uint32_t classNameHash = methodInfo->loader->getHashKey();
    for(uint32_t i = 0; i < LENGTH(BASE_NATIVE_CLASS_LIST); i++) {
        const NativeClass *nativeCls = &BASE_NATIVE_CLASS_LIST[i];
        if(
            classNameHash == nativeCls->hash &&
            strcmp(nativeCls->className, methodInfo->loader->getName()) == 0
        ) {
            for(uint32_t k = 0; k < nativeCls->methodCount; k++) {
                if(
                    nativeCls->methods[k].hash == methodInfo->hash &&
                    strcmp(nativeCls->methods[k].name, methodInfo->name) == 0 &&
                    strcmp(nativeCls->methods[k].desc, methodInfo->desc) == 0
                ) {
                    return (JNMPtr)nativeCls->methods[k].methodPtr;
                }
            }
            break;
        }
    }
    return FlintAPI::System::findNativeMethod(methodInfo);
}
