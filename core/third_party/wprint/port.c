/*
 * Modified for mikuprint: replacement for the Android-only wprintJNI.c.
 * The JNI bridge is not compiled into the portable core; only the API
 * version symbol it defined is still referenced by the native layer.
 */
#include <stddef.h>

int g_API_version = 0;

size_t kp_wprint_strlcpy(char *dst, const char *src, size_t size)
{
    size_t len = 0;
    while (src[len])
        len++;
    if (size) {
        size_t n = len < size - 1 ? len : size - 1;
        for (size_t i = 0; i < n; i++)
            dst[i] = src[i];
        dst[n] = '\0';
    }
    return len;
}
