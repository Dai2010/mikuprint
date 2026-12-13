#define _POSIX_C_SOURCE 200809L
#include "kp_internal.h"

/* mDNS skeleton.
 *
 * TODO(阶段1): open UDP 5353, join 224.0.0.251, send PTR queries for
 *   _ipp._tcp.local, _ipps._tcp.local, _pdl-datastream._tcp.local
 * then parse answers:
 *   PTR  -> instance name (服务实例, 通常就是设备名)
 *   SRV  -> target host + port
 *   TXT  -> ty= / pdl= / UUID= / rp=
 *   A    -> target host -> IPv4, 用它把上面这些挂到扫描出来的 IP 上
 * 匹配到 list[i].ip 后填入 name / mdns_pdl / mdns_ty / uuid.
 * 注意名字里可能出现 "\032" 这类转义，需要按 DNS 的 length-prefixed 标签解码。
 */
void kp_mdns_collect(kp_discovered_device_t *list, int n, int listen_ms)
{
    (void)list;
    (void)n;
    (void)listen_ms;
}
