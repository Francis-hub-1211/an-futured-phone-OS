#ifndef __HOST_BOARD_H
#define __HOST_BOARD_H

/* Native bridges for the Java classes under midp/src/board/, implemented in
 * flint_system_host.cpp on top of host_ui.cpp. The tables follow the native
 * method names/descriptors declared in those Java classes. */

#include "flint_native.h"

jvoid NativeLcd_Init(FNIEnv *env);
jint NativeLcd_Width(FNIEnv *env);
jint NativeLcd_Height(FNIEnv *env);
jvoid NativeLcd_Present(FNIEnv *env, jobject fb);
jint NativeLcd_ReadKey(FNIEnv *env);

jvoid NativeTouch_Init(FNIEnv *env);
jint NativeTouch_Poll(FNIEnv *env);
jvoid NativeTouch_Boost(FNIEnv *env);

jstring NativeSys_SdRoot(FNIEnv *env);
jstring NativeSys_GameJar(FNIEnv *env);
jstring NativeSys_RunArg(FNIEnv *env);
jstring NativeSys_BootMessage(FNIEnv *env);
jobject NativeSys_ReadJarEntry(FNIEnv *env, jstring jar, jstring name);
jstring NativeSys_Prepare(FNIEnv *env, jstring jar);
jvoid NativeSys_Launch(FNIEnv *env, jstring jar);
jvoid NativeSys_ExitToMenu(FNIEnv *env);
jvoid NativeSys_DumpThreads(FNIEnv *env);
jint NativeSys_ProfLevel(FNIEnv *env);
jvoid NativeSys_Vmstat(FNIEnv *env, jstring label);

jobject NativeClass_ReadResource0(FNIEnv *env, jstring name);
jstring NativeThrowable_TraceString0(FNIEnv *env, jobject trace);

/* Board hooks the boot code sets before the VM starts. */
void host_board_set_game(const char *jar_path, const char *cache_path);
const char *host_board_game_jar(void);
const char *host_board_cache_jar(void);
void host_board_request_exit(void);
void host_board_clear_exit(void);
int host_board_exit_requested(void);

inline const NativeMethod lcdMethods[] = {
    NATIVE_METHOD("init",     "()V",   NativeLcd_Init),
    NATIVE_METHOD("width",    "()I",   NativeLcd_Width),
    NATIVE_METHOD("height",   "()I",   NativeLcd_Height),
    NATIVE_METHOD("present",  "([B)V", NativeLcd_Present),
    NATIVE_METHOD("readKey",  "()I",   NativeLcd_ReadKey),
};

inline const NativeMethod touchMethods[] = {
    NATIVE_METHOD("init",  "()V", NativeTouch_Init),
    NATIVE_METHOD("poll",  "()I", NativeTouch_Poll),
    NATIVE_METHOD("boost", "()V", NativeTouch_Boost),
};

inline const NativeMethod sysMethods[] = {
    NATIVE_METHOD("sdRoot",       "()Ljava/lang/String;",                       NativeSys_SdRoot),
    NATIVE_METHOD("gameJar",      "()Ljava/lang/String;",                       NativeSys_GameJar),
    NATIVE_METHOD("runArg",       "()Ljava/lang/String;",                       NativeSys_RunArg),
    NATIVE_METHOD("bootMessage",  "()Ljava/lang/String;",                       NativeSys_BootMessage),
    NATIVE_METHOD("readJarEntry", "(Ljava/lang/String;Ljava/lang/String;)[B",   NativeSys_ReadJarEntry),
    NATIVE_METHOD("prepare",      "(Ljava/lang/String;)Ljava/lang/String;",     NativeSys_Prepare),
    NATIVE_METHOD("launch",       "(Ljava/lang/String;)V",                      NativeSys_Launch),
    NATIVE_METHOD("exitToMenu",   "()V",                                        NativeSys_ExitToMenu),
    NATIVE_METHOD("dumpThreads",  "()V",                                        NativeSys_DumpThreads),
    NATIVE_METHOD("profLevel",    "()I",                                        NativeSys_ProfLevel),
    NATIVE_METHOD("vmstat",       "(Ljava/lang/String;)V",                      NativeSys_Vmstat),
};

inline const NativeMethod throwableMethods[] = {
    NATIVE_METHOD("traceString0", "([I)Ljava/lang/String;", NativeThrowable_TraceString0),
};

#endif /* __HOST_BOARD_H */
