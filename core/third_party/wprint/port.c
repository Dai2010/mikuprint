/*
 * Modified for mikuprint: replacement for the Android-only wprintJNI.c.
 * The JNI bridge is not compiled into the portable core; only the API
 * version symbol it defined is still referenced by the native layer.
 */
int g_API_version = 0;
