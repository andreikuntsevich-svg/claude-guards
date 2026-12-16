#ifndef GUARD_NETWORK_H
#define GUARD_NETWORK_H
// Optional corporate-network rule, on only while the router list file exists.
// Claude may run only while every Wi-Fi or Ethernet-type link with an IPv4 default
// route leads to a listed router. A router is matched by its hardware (MAC) address:
// reading it needs no location permission, and a VPN on top does not change it.
// The rule reads the routing table and the ARP cache. When the router's address is
// not cached, it sends one empty UDP datagram to the router to refresh the cache.
#include <ctype.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <time.h>
#endif

#define CG_WAIT_NETWORK "Waiting for the corporate network."
#define CG_MAX_UPLINKS 16
#define CG_MAX_ROUTERS 64

typedef struct {
    char name[64];
    char gateway[16];
    unsigned char mac[6];
    bool known;
} CGUplink;

// Provided below for each OS, or by a test that defines CG_FAKE_UPLINKS.
// Returns the number of uplinks, or -1 when the routing table cannot be read.
static int systemUplinks(CGUplink *out, int max);

// Accepts 04:f4:1c:52:43:40, 4:f4:1c:52:43:40 and 04-F4-1C-52-43-40.
static inline bool cg_mac(const char *s, unsigned char out[6]) {
    for (int i = 0; i < 6; ++i) {
        int value = 0, digits = 0;
        for (; digits < 2 && isxdigit((unsigned char)*s); ++digits, ++s)
            value = value * 16 + (isdigit((unsigned char)*s) ? *s - '0'
                                                             : tolower((unsigned char)*s) - 'a' + 10);
        if (!digits) return false;
        out[i] = (unsigned char)value;
        if (i < 5 && *s != ':' && *s != '-') return false;
        if (i < 5) ++s;
    }
    return *s == 0;
}

static inline FILE *cg_list_open(char *shown, size_t size) {
#ifdef _WIN32
    const wchar_t *base = _wgetenv(L"APPDATA");
    wchar_t path[1024];
    snprintf(shown, size, "%%APPDATA%%\\claude-guard\\networks");
    if (!base || !*base) { errno = ENOENT; return NULL; }
    int n = swprintf(path, 1024, L"%ls\\claude-guard\\networks", base);
    if (n <= 0 || n >= 1024) { errno = ENAMETOOLONG; return NULL; }
    WideCharToMultiByte(CP_UTF8, 0, path, -1, shown, (int)size, NULL, NULL);
    return _wfopen(path, L"rb");
#else
    // One fixed place per user. XDG_CONFIG_HOME can differ between shells.
    const char *home = getenv("HOME");
    int n;
    if (!home || !*home) { snprintf(shown, size, "~/.config/claude-guard/networks"); errno = ENOENT; return NULL; }
    n = snprintf(shown, size, "%s/.config/claude-guard/networks", home);
    if (n < 0 || (size_t)n >= size) { errno = ENAMETOOLONG; return NULL; }
    return fopen(shown, "r");
#endif
}

// One router per line: its MAC address, then an optional note. # starts a comment.
// Returns the number of routers, 0 when there is no list (the rule is off), or -1
// when the list cannot be read, has an invalid line or lists no router.
static inline int cg_routers(unsigned char routers[][6], int max, char *shown, size_t size) {
    errno = 0;
    FILE *file = cg_list_open(shown, size);
    if (!file) return errno == ENOENT ? 0 : -1;
    char line[256];
    int count = 0;
    bool ok = true, first = true;
    while (ok && fgets(line, sizeof line, file)) {
        char *p = line;
        if (first && !memcmp(p, "\xEF\xBB\xBF", 3)) p += 3;
        first = false;
        if (!strchr(p, '\n') && !feof(file)) { ok = false; break; }
        p += strspn(p, " \t\r\n");
        if (!*p || *p == '#') continue;
        size_t n = strcspn(p, " \t\r\n#");
        char token[32];
        if (n >= sizeof token || count >= max) { ok = false; break; }
        memcpy(token, p, n);
        token[n] = 0;
        ok = cg_mac(token, routers[count++]);
    }
    if (ferror(file)) ok = false;
    fclose(file);
    return ok && count ? count : -1;
}

static inline bool cg_listed(unsigned char routers[][6], int count, const unsigned char mac[6]) {
    for (int i = 0; i < count; ++i)
        if (!memcmp(routers[i], mac, 6)) return true;
    return false;
}

static inline uint64_t cg_now_ms(void) {
#ifdef _WIN32
    return GetTickCount64();
#else
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000;
#endif
}

// NULL when Claude may run: there is no list, or every uplink leads to a listed
// router. Otherwise a short reason. A result is reused for one second unless
// fresh is set, as it is before every launch and every confirmed send.
static inline const char *cg_network(bool fresh) {
    static const char *last;
    static uint64_t checked;
    static bool valid;
    if (!fresh && valid && cg_now_ms() - checked < 1000) return last;
    unsigned char routers[CG_MAX_ROUTERS][6];
    char shown[1024];
    CGUplink links[CG_MAX_UPLINKS];
    int listed = cg_routers(routers, CG_MAX_ROUTERS, shown, sizeof shown);
    int n = listed > 0 ? systemUplinks(links, CG_MAX_UPLINKS) : 0;
    last = NULL;
    if (listed < 0) last = "router list invalid";
    else if (listed > 0 && n < 0) last = "network state unavailable";
    else if (listed > 0 && n == 0) last = "no network";
    for (int i = 0; listed > 0 && i < n && !last; ++i) {
        if (!links[i].known) last = "router address unavailable";
        else if (!cg_listed(routers, listed, links[i].mac)) last = "not on the corporate network";
    }
    checked = cg_now_ms();
    valid = true;
    return last;
}

static inline int cg_network_line(void) {
    unsigned char routers[CG_MAX_ROUTERS][6];
    char shown[1024];
    int listed = cg_routers(routers, CG_MAX_ROUTERS, shown, sizeof shown);
    const char *reason = cg_network(true);
    printf("Network: %s.\n", reason ? reason : listed > 0 ? "corporate" : "any (no router list)");
    return reason ? 1 : 0;
}

// --network: the list file, the current uplinks and whether each one is listed.
static inline int cg_network_report(void) {
    unsigned char routers[CG_MAX_ROUTERS][6];
    char shown[1024];
    CGUplink links[CG_MAX_UPLINKS];
    int listed = cg_routers(routers, CG_MAX_ROUTERS, shown, sizeof shown);
    int n = systemUplinks(links, CG_MAX_UPLINKS);
    if (listed == 0) printf("Router list: %s (not found, any network allowed)\n", shown);
    else if (listed < 0) printf("Router list: %s (invalid, Claude is blocked)\n", shown);
    else printf("Router list: %s (%d router%s)\n", shown, listed, listed == 1 ? "" : "s");
    if (n < 0) puts("Cannot read the routing table.");
    if (n == 0) puts("No IPv4 router on a Wi-Fi or Ethernet link.");
    for (int i = 0; i < n; ++i) {
        const unsigned char *m = links[i].mac;
        if (!links[i].known) printf("  %-12s %-15s  unresolved\n", links[i].name, links[i].gateway);
        else printf("  %-12s %-15s  %02x:%02x:%02x:%02x:%02x:%02x  %s\n", links[i].name,
                    links[i].gateway, m[0], m[1], m[2], m[3], m[4], m[5],
                    listed > 0 && cg_listed(routers, listed, m) ? "listed" : "not listed");
    }
    return cg_network_line();
}

static inline bool cg_add_uplink(CGUplink *out, int *n, const char *name, const char *gateway) {
    for (int i = 0; i < *n; ++i)
        if (!strcmp(out[i].name, name) && !strcmp(out[i].gateway, gateway)) return false;
    CGUplink *u = &out[(*n)++];
    memset(u, 0, sizeof *u);
    snprintf(u->name, sizeof u->name, "%s", name);
    snprintf(u->gateway, sizeof u->gateway, "%s", gateway);
    return true;
}

#ifndef CG_FAKE_UPLINKS
#if defined(__APPLE__) || defined(__linux__)
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

// Make the kernel resolve the router's hardware address. Nothing waits for a reply.
static inline void cg_nudge(struct in_addr ip, unsigned index) {
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) return;
#ifdef IP_BOUND_IF
    setsockopt(s, IPPROTO_IP, IP_BOUND_IF, &index, sizeof index);
#else
    (void)index;
#endif
    struct sockaddr_in to;
    memset(&to, 0, sizeof to);
    to.sin_family = AF_INET;
    to.sin_port = htons(9);
    to.sin_addr = ip;
    (void)sendto(s, "", 0, 0, (struct sockaddr *)&to, sizeof to);
    close(s);
}
#endif

#if defined(__APPLE__)
#include <ifaddrs.h>
#include <net/if.h>
#include <net/if_dl.h>
#include <net/if_types.h>
#include <net/route.h>
#include <sys/sysctl.h>
#define CG_SA_SIZE(sa) ((sa)->sa_len ? 1 + (((sa)->sa_len - 1) | (sizeof(uint32_t) - 1)) \
                                     : sizeof(uint32_t))

static inline char *cg_route_table(int op, int flags, size_t *len) {
    int mib[6] = {CTL_NET, PF_ROUTE, 0, AF_INET, op, flags};
    for (int tries = 0; tries < 4; ++tries) {
        if (sysctl(mib, 6, NULL, len, NULL, 0) < 0) return NULL;
        *len += *len / 8 + 1024;
        char *buf = malloc(*len);
        if (!buf) return NULL;
        if (!sysctl(mib, 6, buf, len, NULL, 0)) return buf;
        free(buf);
        if (errno != ENOMEM) return NULL;
    }
    return NULL;
}

static inline bool cg_arp(struct in_addr ip, unsigned index, unsigned char mac[6]) {
    size_t len = 0;
    char *buf = cg_route_table(NET_RT_FLAGS, RTF_LLINFO, &len);
    if (!buf) return false;
    bool found = false;
    for (char *p = buf; !found && p + sizeof(struct rt_msghdr) <= buf + len;) {
        struct rt_msghdr *m = (struct rt_msghdr *)p;
        if (!m->rtm_msglen) break;
        char *end = p + m->rtm_msglen;
        struct sockaddr_in *dst = (struct sockaddr_in *)(m + 1);
        struct sockaddr_dl *dl = (struct sockaddr_dl *)((char *)dst + CG_SA_SIZE((struct sockaddr *)dst));
        if ((char *)dl + sizeof *dl <= end && dst->sin_family == AF_INET &&
            dst->sin_addr.s_addr == ip.s_addr && dl->sdl_family == AF_LINK &&
            dl->sdl_index == index && dl->sdl_alen == 6) {
            memcpy(mac, LLADDR(dl), 6);
            found = true;
        }
        p = end;
    }
    free(buf);
    return found;
}

static inline bool cg_ethernet(struct ifaddrs *list, const char *name) {
    for (struct ifaddrs *a = list; a; a = a->ifa_next)
        if (a->ifa_addr && a->ifa_addr->sa_family == AF_LINK && !strcmp(a->ifa_name, name))
            return ((struct sockaddr_dl *)a->ifa_addr)->sdl_type == IFT_ETHER &&
                   (a->ifa_flags & (IFF_UP | IFF_RUNNING)) == (IFF_UP | IFF_RUNNING);
    return false;
}

static int systemUplinks(CGUplink *out, int max) {
    size_t len = 0;
    char *buf = cg_route_table(NET_RT_DUMP, 0, &len);
    struct ifaddrs *interfaces = NULL;
    if (!buf || getifaddrs(&interfaces) < 0) { free(buf); return -1; }
    int n = 0;
    for (char *p = buf; n < max && p + sizeof(struct rt_msghdr) <= buf + len;) {
        struct rt_msghdr *m = (struct rt_msghdr *)p;
        if (!m->rtm_msglen) break;
        char *q = (char *)(m + 1), *end = p + m->rtm_msglen;
        p = end;
        if ((m->rtm_flags & (RTF_UP | RTF_GATEWAY)) != (RTF_UP | RTF_GATEWAY)) continue;
        struct sockaddr *sa[RTAX_MAX] = {0};
        for (int i = 0; i < RTAX_MAX && q < end; ++i) {
            if (!(m->rtm_addrs & (1 << i))) continue;
            sa[i] = (struct sockaddr *)q;
            q += CG_SA_SIZE(sa[i]);
        }
        struct sockaddr_in *dst = (struct sockaddr_in *)sa[RTAX_DST];
        struct sockaddr_in *gw = (struct sockaddr_in *)sa[RTAX_GATEWAY];
        const unsigned char *mask = (const unsigned char *)sa[RTAX_NETMASK];
        if (q > end || !dst || !gw || dst->sin_family != AF_INET || dst->sin_addr.s_addr ||
            gw->sin_family != AF_INET) continue;
        bool wide = true;
        for (int b = 4; mask && b < mask[0] && b < 8; ++b) wide = wide && !mask[b];
        char name[IF_NAMESIZE], gateway[16];
        if (!wide || !if_indextoname(m->rtm_index, name) || !cg_ethernet(interfaces, name) ||
            !inet_ntop(AF_INET, &gw->sin_addr, gateway, sizeof gateway) ||
            !cg_add_uplink(out, &n, name, gateway)) continue;
        CGUplink *u = &out[n - 1];
        u->known = cg_arp(gw->sin_addr, m->rtm_index, u->mac);
        for (int tries = 0; !u->known && tries < 6; ++tries) {
            if (!tries) cg_nudge(gw->sin_addr, m->rtm_index);
            poll(NULL, 0, 50);
            u->known = cg_arp(gw->sin_addr, m->rtm_index, u->mac);
        }
    }
    freeifaddrs(interfaces);
    free(buf);
    return n;
}

#elif defined(__linux__)
static inline bool cg_arp(struct in_addr ip, const char *device, unsigned char mac[6]) {
    FILE *file = fopen("/proc/net/arp", "r");
    if (!file) return false;
    char line[256], address[64], hardware[64], name[64];
    unsigned flags;
    bool found = false;
    if (fgets(line, sizeof line, file))
        while (!found && fgets(line, sizeof line, file)) {
            struct in_addr a;
            found = sscanf(line, "%63s %*s %x %63s %*s %63s", address, &flags, hardware, name) == 4 &&
                    (flags & 2) && !strcmp(name, device) && inet_pton(AF_INET, address, &a) == 1 &&
                    a.s_addr == ip.s_addr && cg_mac(hardware, mac);
        }
    fclose(file);
    return found;
}

static int systemUplinks(CGUplink *out, int max) {
    FILE *file = fopen("/proc/net/route", "r");
    if (!file) return -1;
    char line[512];
    int n = 0;
    if (!fgets(line, sizeof line, file)) { fclose(file); return -1; }
    while (n < max && fgets(line, sizeof line, file)) {
        char name[64], path[128], gateway[16];
        unsigned long dst, gw, mask;
        unsigned flags;
        if (sscanf(line, "%63s %lx %lx %x %*d %*d %*d %lx", name, &dst, &gw, &flags, &mask) != 5 ||
            dst || mask || !gw || (flags & 3) != 3) continue;
        // ARPHRD_ETHER covers Wi-Fi, Ethernet and USB tethering. Tunnels are skipped.
        snprintf(path, sizeof path, "/sys/class/net/%s/type", name);
        FILE *typeFile = fopen(path, "r");
        int type = -1;
        if (typeFile) {
            if (fscanf(typeFile, "%d", &type) != 1) type = -1;
            fclose(typeFile);
        }
        struct in_addr ip = { .s_addr = (uint32_t)gw };
        if (type != 1 || !inet_ntop(AF_INET, &ip, gateway, sizeof gateway) ||
            !cg_add_uplink(out, &n, name, gateway)) continue;
        CGUplink *u = &out[n - 1];
        u->known = cg_arp(ip, name, u->mac);
        for (int tries = 0; !u->known && tries < 6; ++tries) {
            if (!tries) cg_nudge(ip, 0);
            poll(NULL, 0, 50);
            u->known = cg_arp(ip, name, u->mac);
        }
    }
    fclose(file);
    return n;
}

#elif defined(_WIN32)
// Hardware adapters only: VPN and other virtual adapters ride on a physical link.
static int systemUplinks(CGUplink *out, int max) {
    MIB_IPFORWARD_TABLE2 *table = NULL;
    if (GetIpForwardTable2(AF_INET, &table) != NO_ERROR) return -1;
    int n = 0;
    for (ULONG i = 0; i < table->NumEntries && n < max; ++i) {
        MIB_IPFORWARD_ROW2 *route = &table->Table[i];
        const unsigned char *hop = (const unsigned char *)&route->NextHop.Ipv4.sin_addr;
        if (route->DestinationPrefix.PrefixLength || !(hop[0] | hop[1] | hop[2] | hop[3])) continue;
        MIB_IF_ROW2 link;
        memset(&link, 0, sizeof link);
        link.InterfaceLuid = route->InterfaceLuid;
        if (GetIfEntry2(&link) != NO_ERROR || !link.InterfaceAndOperStatusFlags.HardwareInterface ||
            link.OperStatus != IfOperStatusUp) continue;
        char name[64], gateway[16];
        if (!WideCharToMultiByte(CP_UTF8, 0, link.Alias, -1, name, sizeof name, NULL, NULL))
            snprintf(name, sizeof name, "if%lu", (unsigned long)route->InterfaceIndex);
        snprintf(gateway, sizeof gateway, "%u.%u.%u.%u", (unsigned)hop[0], (unsigned)hop[1],
                 (unsigned)hop[2], (unsigned)hop[3]);
        if (!cg_add_uplink(out, &n, name, gateway)) continue;
        MIB_IPNET_ROW2 neighbor;
        memset(&neighbor, 0, sizeof neighbor);
        neighbor.Address.Ipv4 = route->NextHop.Ipv4;
        neighbor.Address.si_family = AF_INET;
        neighbor.InterfaceLuid = route->InterfaceLuid;
        if (ResolveIpNetEntry2(&neighbor, NULL) == NO_ERROR && neighbor.PhysicalAddressLength == 6) {
            memcpy(out[n - 1].mac, neighbor.PhysicalAddress, 6);
            out[n - 1].known = true;
        }
    }
    FreeMibTable(table);
    return n;
}
#endif
#endif
#endif
