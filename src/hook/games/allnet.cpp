// windowsloader - runs Windows arcade games with emulated cabinet hardware
// Copyright (C) 2026 Benjamin Maurin - njz3
// License: GNU General Public License version 3 (GPL v3)
//
// This program is free software: you can redistribute it and/or modify it under the terms of
// the GNU General Public License version 3 as published by the Free Software Foundation.
// It is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even
// the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the LICENSE
// file for the full text. The author reserves the right to change the license of this code.
//
// Code taken from MAME, linuxloader, sm2-emu, Flycast or segatools stays under the license of
// its own project; such code is marked with its origin.

// ALL.Net, Sega's network service, and Aime's server, played on this PC for an ALLS's amdaemon.exe
// (Sega World Drivers Championship, alls.cpp), in amdaemon's process, and the game's title server
// ("ABaaS"), in the game's:
// - the names amdaemon looks up (DnsQuery_A, DnsQueryEx and getaddrinfo, its import table) are
//   answered as segatools' hooks/dns.c (Unlicense) answers them: the name is replaced by an address
//   and the query made with it. naominet.jp, ib.naominet.jp and aime.naominet.jp (or in ROT13) are 192.0.2.1
//   (TEST-NET-1, RFC 5737: never routed; ALL.Net's library refuses 0.0.0.0/8, 127.0.0.0/8 and
//   240.0.0.0/4), the shop's router and its broadband line (tenporouter.loc, bbrouter.loc) the
//   cabinet's gateway (netenv.cpp); the mobile and DSL lines' routers are not found;
// - its connections to 192.0.2.1:80 (ALL.Net's HTTP) go to the server below, on 127.0.0.1:40180, or
//   to TITLE_HOST:TITLE_PORT when TITLE_SERVER=ARTEMIS; those to 192.0.2.1:22345 always to the Aime
//   server, on 127.0.0.1:40182;
// - that server answers POST /sys/servlet/PowerOn, ALL.Net's authentication, with the fields
//   ARTEMiS's core/allnet.py gives (its fields, not its code); with "Pragma: DFI" the body is zlib
//   then base64, both ways. The title server it gives the game (uri, a host: the game's library
//   makes "http://" uri ":80" of it, +0x2626f28) is 192.0.2.1 by default, or Artemis when
//   TITLE_SERVER=ARTEMIS (uri/host = TITLE_HOST, no default: empty stays LOCAL; the game's
//   connections to that host:80 go to TITLE_PORT, default 80). LOCAL keeps the in-process ABaaS on 127.0.0.1:40181;
// - the title server, in the game's process (below), answers its startup's requests: the
//   season's, events' and settings' data (/api/data/load), empty rankings, the rest acknowledged;
// - the Aime server (below) gives every card the same user, unless TITLE_SERVER=ARTEMIS: the
//   cards' lookups and registrations are then asked of Artemis's Aimedb (TITLE_HOST:22345).

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "display.h"
#include "filecrc.h"
#include "game.h"
#include "hooks.h"
#include "link.h"
#include "log.h"
#include "settings.h"

#define SERVER_PORT 40180 // ALL.Net, in amdaemon
#define TITLE_PORT 40181  // the title server, in the game
#define AIME_PORT 40182   // the Aime server, in amdaemon
#define MATCHING_PORT 55000 // UNetBattleClient, matching_server_* from the title server

static int g_serverPort = SERVER_PORT; // this process's server's
#define ALLNET_ADDRESS "192.0.2.1"     // ALL.Net's names' answer
#define ALLNET_ADDRESS_N 0x010200C0u // the same, in network order

static char g_titleUri[64] = ALLNET_ADDRESS; // PowerOn uri/host (hostname only: the game adds :80)
static int g_titleArtemis;                   // TITLE_SERVER=ARTEMIS
static int g_titleHostPort;                  // TITLE_PORT; 80 = the game already talks to Artemis

// Read on first use: the game's module starts (wl_game_init) before windowsloader reads the settings
// (wl_settings_init), so wl_allnet_game and wl_allnet_start would only see the defaults.
static BOOL CALLBACK title_load(PINIT_ONCE, PVOID, PVOID *)
{
    char server[WL_OPTION_VALUE_SIZE];
    wl_game_option("TITLE_SERVER", server, sizeof server);
    if (_stricmp(server, "ARTEMIS"))
        return TRUE;
    char host[WL_OPTION_VALUE_SIZE], portStr[WL_OPTION_VALUE_SIZE];
    wl_game_option("TITLE_HOST", host, sizeof host);
    wl_game_option("TITLE_PORT", portStr, sizeof portStr);
    if (!host[0])
    {
        // No server built in: each player names their own. Without one the game stays offline (LOCAL)
        wl_log("allnet: TITLE_SERVER=ARTEMIS but TITLE_HOST is empty: no server set, the game stays offline (LOCAL). "
               "Set your server's address in the game's options (TITLE_HOST)");
        return TRUE;
    }
    // "192.168.1.10:8188": the port written with the host wins over TITLE_PORT
    char *colon = strchr(host, ':');
    if (colon)
    {
        *colon = 0;
        snprintf(portStr, sizeof portStr, "%s", colon + 1);
    }
    snprintf(g_titleUri, sizeof g_titleUri, "%s", host);
    g_titleArtemis = 1;
    g_titleHostPort = atoi(portStr);
    if (g_titleHostPort <= 0 || g_titleHostPort > 65535)
        g_titleHostPort = 80;
    wl_log("allnet: title server is Artemis %s, port %d (Aime :22345)", g_titleUri, g_titleHostPort);
    return TRUE;
}

static void title_from_options(void)
{
    static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
    InitOnceExecuteOnce(&once, title_load, NULL, NULL);
}

static int title_artemis(void)
{
    title_from_options();
    return g_titleArtemis;
}

static unsigned long aime_artemis_ip(void); // for the billing's name, in address_of

static char g_router[16]; // the cabinet's gateway, "192.168.172.1"

// ------------------------------------------------------------------------------
// Base64 and zlib (RFC 1950 and 1951): what ALL.Net's "DFI" bodies are
// ------------------------------------------------------------------------------

static const char g_b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static int base64_decode(const char *in, int n, unsigned char *out, int room)
{
    unsigned v = 0;
    int bits = 0, len = 0;
    for (int i = 0; i < n && in[i] != '='; i++)
    {
        const char *p = strchr(g_b64, in[i]);
        if (!p || !in[i])
            continue; // line breaks
        v = v << 6 | (unsigned)(p - g_b64);
        bits += 6;
        if (bits >= 8)
        {
            bits -= 8;
            if (len < room)
                out[len++] = (unsigned char)(v >> bits);
        }
    }
    return len;
}

static int base64_encode(const unsigned char *in, int n, char *out, int room)
{
    int len = 0;
    for (int i = 0; i < n && len + 4 < room; i += 3)
    {
        unsigned v = in[i] << 16 | (i + 1 < n ? in[i + 1] << 8 : 0) | (i + 2 < n ? in[i + 2] : 0);
        out[len++] = g_b64[v >> 18 & 63];
        out[len++] = g_b64[v >> 12 & 63];
        out[len++] = i + 1 < n ? g_b64[v >> 6 & 63] : '=';
        out[len++] = i + 2 < n ? g_b64[v & 63] : '=';
    }
    out[len] = 0;
    return len;
}

// Inflate: Huffman codes canonical, decoded bit by bit (the code's first value and index per length)
struct Bits
{
    const unsigned char *p, *end;
    int bit, bad;
};

static unsigned get_bits(Bits *b, int n)
{
    unsigned v = 0;
    for (int i = 0; i < n; i++)
    {
        if (b->p >= b->end)
        {
            b->bad = 1;
            return 0;
        }
        v |= (unsigned)(*b->p >> b->bit & 1) << i;
        if (++b->bit == 8)
            b->bit = 0, b->p++;
    }
    return v;
}

struct Huffman
{
    unsigned short count[16], symbol[288];
};

static void huffman(Huffman *h, const unsigned char *lengths, int n)
{
    unsigned short offset[16];
    memset(h->count, 0, sizeof h->count);
    for (int i = 0; i < n; i++)
        h->count[lengths[i]]++;
    h->count[0] = 0;
    offset[1] = 0;
    for (int len = 1; len < 15; len++)
        offset[len + 1] = (unsigned short)(offset[len] + h->count[len]);
    for (int i = 0; i < n; i++)
        if (lengths[i])
            h->symbol[offset[lengths[i]]++] = (unsigned short)i;
}

static int decode(Bits *b, const Huffman *h)
{
    int code = 0, first = 0, index = 0;
    for (int len = 1; len < 16; len++)
    {
        code |= (int)get_bits(b, 1);
        int count = h->count[len];
        if (code - first < count)
            return h->symbol[index + code - first];
        index += count;
        first = (first + count) << 1;
        code <<= 1;
    }
    b->bad = 1;
    return -1;
}

// A zlib stream into out; the length written, -1 when it is not one
static int inflate_zlib(const unsigned char *in, int n, unsigned char *out, int room)
{
    static const unsigned short lengthBase[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const unsigned char lengthExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const unsigned short distBase[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097,
                                                6145, 8193, 12289, 16385, 24577};
    static const unsigned char distExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    static const unsigned char order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    if (n < 6 || (in[0] & 0x0F) != 8 || (in[0] << 8 | in[1]) % 31)
        return -1;
    Bits b = {in + 2, in + n, 0, 0};
    int len = 0, last;
    do
    {
        last = (int)get_bits(&b, 1);
        int type = (int)get_bits(&b, 2);
        if (type == 0)
        {
            if (b.bit)
                b.bit = 0, b.p++;
            if (b.end - b.p < 4)
                return -1;
            int stored = b.p[0] | b.p[1] << 8;
            b.p += 4;
            if (b.end - b.p < stored || len + stored > room)
                return -1;
            memcpy(out + len, b.p, stored);
            b.p += stored;
            len += stored;
            continue;
        }
        if (type == 3)
            return -1;
        static Huffman lit, dist; // under g_inflateLock
        unsigned char lengths[320];
        if (type == 1)
        {
            for (int i = 0; i < 288; i++)
                lengths[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
            huffman(&lit, lengths, 288);
            memset(lengths, 5, 30);
            huffman(&dist, lengths, 30);
        }
        else
        {
            int nlit = (int)get_bits(&b, 5) + 257, ndist = (int)get_bits(&b, 5) + 1, ncode = (int)get_bits(&b, 4) + 4;
            memset(lengths, 0, sizeof lengths);
            for (int i = 0; i < ncode; i++)
                lengths[order[i]] = (unsigned char)get_bits(&b, 3);
            Huffman codes;
            huffman(&codes, lengths, 19);
            memset(lengths, 0, sizeof lengths);
            for (int i = 0; i < nlit + ndist && !b.bad;)
            {
                int sym = decode(&b, &codes), repeat = 0, value = 0;
                if (sym < 0)
                    return -1;
                if (sym < 16)
                {
                    lengths[i++] = (unsigned char)sym;
                    continue;
                }
                if (sym == 16 && i)
                    value = lengths[i - 1], repeat = 3 + (int)get_bits(&b, 2);
                else if (sym == 17)
                    repeat = 3 + (int)get_bits(&b, 3);
                else if (sym == 18)
                    repeat = 11 + (int)get_bits(&b, 7);
                else
                    return -1;
                if (i + repeat > nlit + ndist)
                    return -1;
                while (repeat--)
                    lengths[i++] = (unsigned char)value;
            }
            huffman(&lit, lengths, nlit);
            huffman(&dist, lengths + nlit, ndist);
        }
        for (;;)
        {
            int sym = decode(&b, &lit);
            if (b.bad || sym < 0)
                return -1;
            if (sym < 256)
            {
                if (len >= room)
                    return -1;
                out[len++] = (unsigned char)sym;
                continue;
            }
            if (sym == 256)
                break;
            sym -= 257;
            if (sym >= 29)
                return -1;
            int length = lengthBase[sym] + (int)get_bits(&b, lengthExtra[sym]);
            int d = decode(&b, &dist);
            if (d < 0 || d >= 30)
                return -1;
            int distance = distBase[d] + (int)get_bits(&b, distExtra[d]);
            if (distance > len || len + length > room)
                return -1;
            for (int i = 0; i < length; i++, len++)
                out[len] = out[len - distance];
        }
    } while (!last && !b.bad);
    return b.bad ? -1 : len;
}

// Deflate without compression (stored blocks), in a zlib stream
static int deflate_zlib(const unsigned char *in, int n, unsigned char *out, int room)
{
    if (room < n + 6 + 5 * (n / 65535 + 1))
        return -1;
    int len = 0;
    out[len++] = 0x78, out[len++] = 0x01;
    int at = 0;
    do
    {
        int block = n - at > 65535 ? 65535 : n - at;
        out[len++] = at + block == n;
        out[len++] = (unsigned char)block, out[len++] = (unsigned char)(block >> 8);
        out[len++] = (unsigned char)~block, out[len++] = (unsigned char)(~block >> 8);
        memcpy(out + len, in + at, block);
        len += block, at += block;
    } while (at < n);
    unsigned a = 1, b = 0;
    for (int i = 0; i < n; i++)
        a = (a + in[i]) % 65521, b = (b + a) % 65521;
    unsigned adler = b << 16 | a;
    out[len++] = (unsigned char)(adler >> 24), out[len++] = (unsigned char)(adler >> 16);
    out[len++] = (unsigned char)(adler >> 8), out[len++] = (unsigned char)adler;
    return len;
}

static CRITICAL_SECTION g_inflateLock;

// ------------------------------------------------------------------------------
// The names amdaemon looks up
// ------------------------------------------------------------------------------

// The address a name is answered with, g_absent for a name not found, NULL for the others. The
// cabinet is on a broadband line behind the shop's router (amdaemon's config: support_line
// broadband): tenporouter.loc and bbrouter.loc are found, mobirouter.loc and dslrouter.loc not
// (tenporouter.loc and mobirouter.loc both found: error 8005, "Network type error (WAN)")
static const char g_absent[] = "(not found)";

// A name in ROT13: the one older amdaemons look up (Initial D Zero v1.31's: anbzvarg.wc for
// naominet.jp, nvzr.anbzvarg.wc for aime.naominet.jp)
static void rot13(const char *name, char *out, size_t size)
{
    size_t i = 0;
    for (; name[i] && i + 1 < size; i++)
    {
        char c = name[i];
        if (c >= 'a' && c <= 'z')
            c = (char)('a' + (c - 'a' + 13) % 26);
        else if (c >= 'A' && c <= 'Z')
            c = (char)('A' + (c - 'A' + 13) % 26);
        out[i] = c;
    }
    out[i] = 0;
}

static const char *address_of(const char *name)
{
    static const char *local[] = {"naominet.jp", "ib.naominet.jp", "aime.naominet.jp"};
    static const char *routers[] = {"tenporouter.loc", "bbrouter.loc"};
    static const char *absent[] = {"mobirouter.loc", "dslrouter.loc"};
    char decoded[256] = "";
    if (name)
        rot13(name, decoded, sizeof decoded);
    // Billing host (ib.naominet.jp): resolve to Artemis's real LAN IP so alpb fills Auth Server IP
    // and dials :8443 on the title host (Docker-published). 192.0.2.1 never lands in that field.
    if (name && title_artemis() && (!_stricmp(name, "ib.naominet.jp") || !_stricmp(decoded, "ib.naominet.jp")))
    {
        static char billingIp[16];
        unsigned long ip = aime_artemis_ip();
        if (ip && ip != INADDR_NONE)
        {
            const unsigned char *b = (const unsigned char *)&ip;
            snprintf(billingIp, sizeof billingIp, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
            return billingIp;
        }
    }
    // Initial D 7's game servers (initialD.ini USERDB/MATCH/EVENT_SERVER_ADDR_n: id7-gm01.sega-initiald.net,
    // linux050.am3.sega.co.jp...): Initial D 7 has no server list from the shop's database, as Initial D
    // 8 has, and dials those names itself. All on the title host, as the billing.
    size_t nlen = name ? strlen(name) : 0;
    static const char *const games[] = {".sega-initiald.net", ".am3.sega.co.jp", "sega-initiald.cn"};
    for (int i = 0; name && title_artemis() && i < (int)(sizeof games / sizeof games[0]); i++)
    {
        size_t g = strlen(games[i]);
        if (nlen >= g && !_stricmp(name + nlen - g, games[i]))
        {
            static char gameIp[16];
            unsigned long ip = aime_artemis_ip();
            if (ip && ip != INADDR_NONE)
            {
                const unsigned char *b = (const unsigned char *)&ip;
                snprintf(gameIp, sizeof gameIp, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
                return gameIp;
            }
        }
    }
    for (int i = 0; name && i < (int)(sizeof local / sizeof local[0]); i++)
        if (!_stricmp(name, local[i]) || !_stricmp(decoded, local[i]))
            return ALLNET_ADDRESS;
    // amdaemon's play log (<game>.amlog.sys-all.net:80, ALL.Net accounting): answered here too. A game
    // Sega has closed has no such name (SDDF: Initial D Zero), and its ALL.Net icon stays yellow without it
    size_t len = name ? strlen(name) : 0;
    static const char amlog[] = ".amlog.sys-all.net";
    if (len > sizeof amlog - 1 && !_stricmp(name + len - (sizeof amlog - 1), amlog))
        return ALLNET_ADDRESS;
    for (int i = 0; name && i < (int)(sizeof routers / sizeof routers[0]); i++)
        if (!_stricmp(name, routers[i]))
            return g_router;
    for (int i = 0; name && i < (int)(sizeof absent / sizeof absent[0]); i++)
        if (!_stricmp(name, absent[i]))
            return g_absent;
    return NULL;
}

#define WL_DNS_NAME_ERROR 9003 // DNS_ERROR_RCODE_NAME_ERROR

struct WlDnsQueryResult // DNS_QUERY_RESULT
{
    ULONG version;
    LONG status;
    ULONG64 options;
    void *records;
    void *reserved;
};

static const wchar_t *address_ofW(const wchar_t *name)
{
    if (!name)
        return NULL;
    char n[256];
    WideCharToMultiByte(CP_ACP, 0, name, -1, n, sizeof n, NULL, NULL);
    const char *a = address_of(n);
    if (!a)
        return NULL;
    if (a == g_absent)
        return L"";
    static wchar_t addresses[2][16]; // ALL.Net's and the router's, kept for the queries' life
    wchar_t *w = addresses[a == g_router];
    MultiByteToWideChar(CP_ACP, 0, a, -1, w, 16);
    return w;
}

static void log_name(const char *how, const char *name, const char *address)
{
    static volatile LONG logged;
    if (InterlockedIncrement(&logged) <= 40)
        wl_log("allnet: %s \"%s\" -> %s", how, name ? name : "", address ? address : "(the PC's answer)");
}

static LONG(WINAPI *oDnsQuery_A)(PCSTR, WORD, DWORD, PVOID, void **, PVOID *);
static LONG WINAPI allnet_DnsQuery_A(PCSTR name, WORD type, DWORD options, PVOID extra, void **results, PVOID *reserved)
{
    const char *a = address_of(name);
    log_name("DnsQuery_A", name, a);
    if (a == g_absent)
    {
        if (results)
            *results = NULL;
        return WL_DNS_NAME_ERROR;
    }
    return oDnsQuery_A(a ? a : name, type, options, extra, results, reserved);
}

struct WlDnsQueryRequest // DNS_QUERY_REQUEST, version 1
{
    ULONG version;
    PCWSTR name;
    WORD type;
    ULONG64 options;
    void *servers;
    ULONG interfaceIndex;
    void *callback;
    void *context;
};

static LONG(WINAPI *oDnsQueryEx)(WlDnsQueryRequest *, void *, void *);
static LONG WINAPI allnet_DnsQueryEx(WlDnsQueryRequest *request, void *results, void *cancel)
{
    const wchar_t *a = request && request->version == 1 ? address_ofW(request->name) : NULL;
    char n[256] = "", u[32] = "";
    if (request && request->name)
        WideCharToMultiByte(CP_ACP, 0, request->name, -1, n, sizeof n, NULL, NULL);
    if (a)
        WideCharToMultiByte(CP_ACP, 0, a, -1, u, sizeof u, NULL, NULL);
    log_name("DnsQueryEx", n, a ? (a[0] ? u : g_absent) : NULL);
    if (!a)
        return oDnsQueryEx(request, results, cancel);
    if (!a[0]) // not found, at once: the query done synchronously
    {
        WlDnsQueryResult *r = (WlDnsQueryResult *)results;
        if (r)
            r->status = WL_DNS_NAME_ERROR, r->records = NULL;
        return WL_DNS_NAME_ERROR;
    }
    WlDnsQueryRequest copy = *request;
    copy.name = a;
    return oDnsQueryEx(&copy, results, cancel);
}

static int(WSAAPI *ogetaddrinfo)(PCSTR, PCSTR, const ADDRINFOA *, PADDRINFOA *);
static int WSAAPI allnet_getaddrinfo(PCSTR node, PCSTR service, const ADDRINFOA *hints, PADDRINFOA *result)
{
    const char *a = address_of(node);
    log_name("getaddrinfo", node, a);
    if (a == g_absent)
    {
        if (result)
            *result = NULL;
        return WSAHOST_NOT_FOUND;
    }
    return ogetaddrinfo(a ? a : node, service, hints, result);
}

static hostent *(WSAAPI *ogethostbyname)(const char *);
static hostent *WSAAPI allnet_gethostbyname(const char *name)
{
    const char *a = address_of(name);
    log_name("gethostbyname", name, a);
    if (a == g_absent)
    {
        WSASetLastError(WSAHOST_NOT_FOUND);
        return NULL;
    }
    return ogethostbyname(a ? a : name); // an address's text gives its own hostent
}

static volatile LONG g_titleIp; // TITLE_HOST's address, 0 not found (yet)

static unsigned long title_lookup(void)
{
    ADDRINFOA hints = {}, *info = NULL;
    hints.ai_family = AF_INET;
    int(WSAAPI *gai)(PCSTR, PCSTR, const ADDRINFOA *, PADDRINFOA *) = ogetaddrinfo ? ogetaddrinfo : getaddrinfo;
    unsigned long ip = 0;
    if (gai && !gai(g_titleUri, NULL, &hints, &info) && info)
    {
        ip = ((sockaddr_in *)info->ai_addr)->sin_addr.s_addr;
        freeaddrinfo(info);
    }
    return ip;
}

// The name not found at first asked again: the network may come up after the game. On a thread of its
// own: a DNS server that does not answer holds each question for seconds, which the game would feel
static DWORD WINAPI title_lookup_thread(LPVOID)
{
    unsigned long ip;
    while (!(ip = title_lookup()))
        Sleep(5000);
    InterlockedExchange(&g_titleIp, (LONG)ip);
    const unsigned char *b = (const unsigned char *)&ip;
    wl_log("allnet: the server's name %s found: %u.%u.%u.%u", g_titleUri, b[0], b[1], b[2], b[3]);
    return 0;
}

static BOOL CALLBACK title_first(PINIT_ONCE, PVOID, PVOID *)
{
    unsigned long ip = g_titleUri[0] ? inet_addr(g_titleUri) : 0;
    if (!g_titleUri[0] || (ip != INADDR_NONE && ip != INADDR_ANY))
    {
        g_titleIp = (LONG)ip;
        return TRUE;
    }
    g_titleIp = (LONG)title_lookup();
    if (!g_titleIp)
    {
        wl_log("allnet: the server's name %s not found yet, asked again every 5 s", g_titleUri);
        HANDLE t = CreateThread(NULL, 0, title_lookup_thread, NULL, 0, NULL);
        if (t)
            CloseHandle(t);
    }
    return TRUE;
}

static unsigned long aime_artemis_ip(void)
{
    title_from_options();
    // The threads that come during the first lookup wait for its answer: a 0 would send them to no server
    static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
    InitOnceExecuteOnce(&once, title_first, NULL, NULL);
    return (unsigned long)g_titleIp;
}

// ALL.Net's HTTP (192.0.2.1:80 once its name is answered) to the server, Aime's (192.0.2.1:22345) to
// the Aime server; TITLE_SERVER=ARTEMIS sends ALL.Net's HTTP and the title host's port 80 to
// TITLE_HOST:TITLE_PORT. 1 when the connection is redirected, to then filled
static int to_server(const sockaddr *a, int len, sockaddr_in *to, const char *how)
{
    const sockaddr_in *in = (const sockaddr_in *)a;
    if (a && len >= (int)sizeof(sockaddr_in) && a->sa_family == AF_INET)
    {
        static volatile LONG logged;
        // The Aime server stays on this PC even when TITLE_SERVER=ARTEMIS: with hello and campaigns
        // forwarded to Artemis :22345, amdaemon closes the reader and the attract screen shows "Aime
        // under maintenance". Only the cards' lookups are asked of Artemis (aime_answer).
        unsigned long titleIp = title_artemis() ? aime_artemis_ip() : 0;
        int titlePort = g_titleHostPort > 0 && g_titleHostPort < 65536 ? g_titleHostPort : 80;
        // ALL.Net PowerOn (192.0.2.1:80): Artemis TITLE_HOST:TITLE_PORT, else local :40180.
        // Aimedb :22345 stays local.
        int port = 0;
        if (in->sin_addr.s_addr == ALLNET_ADDRESS_N)
        {
            if (in->sin_port == htons(80))
                port = titleIp ? -1 : g_serverPort; // -1: the title host, below
            else if (in->sin_port == htons(22345))
                port = AIME_PORT;
        }
        // Title host:80 (uri from PowerOn) -> TITLE_HOST:TITLE_PORT. ID8's AUTH client often writes
        // the peer IP in host order into sin_addr (10.1.168.192 for 192.168.1.10), so match both.
        int titleProxy = 0;
        if (titleIp && in->sin_port == htons(80))
        {
            unsigned long titleHost = ntohl(titleIp);
            unsigned long gwNet = inet_addr(g_router[0] ? g_router : "192.168.1.1");
            unsigned long gwHost = gwNet != INADDR_NONE ? ntohl(gwNet) : 0xC0A80101u;
            if (in->sin_addr.s_addr == titleIp || in->sin_addr.s_addr == titleHost ||
                (gwNet != INADDR_NONE && (in->sin_addr.s_addr == gwNet || in->sin_addr.s_addr == gwHost)))
                titleProxy = 1;
        }
        static volatile LONG loggedLocal;
        int local = in->sin_addr.s_addr == htonl(INADDR_LOOPBACK);
        if (InterlockedIncrement(local ? &loggedLocal : &logged) <= 80)
        {
            const unsigned char *b = (const unsigned char *)&in->sin_addr;
            if (titleProxy || port < 0)
            {
                const unsigned char *t = (const unsigned char *)&titleIp;
                wl_log("allnet: %s %u.%u.%u.%u:%u -> %u.%u.%u.%u:%d (Artemis)", how, b[0], b[1], b[2], b[3], ntohs(in->sin_port), t[0],
                       t[1], t[2], t[3], titlePort);
            }
            else
                wl_log("allnet: %s %u.%u.%u.%u:%u%s", how, b[0], b[1], b[2], b[3], ntohs(in->sin_port), port ? " -> this PC's server" : "");
        }
        if (titleProxy || port < 0)
        {
            *to = *in;
            to->sin_addr.s_addr = titleIp;
            to->sin_port = htons((u_short)titlePort);
            return 1;
        }
        // Billing HTTPS (ib.naominet.jp:8443) → Artemis billing (needs :8443 open on TITLE_HOST).
        if (titleIp && in->sin_addr.s_addr == ALLNET_ADDRESS_N && in->sin_port == htons(8443))
        {
            *to = *in;
            to->sin_addr.s_addr = titleIp;
            return 1;
        }
        if (port > 0)
        {
            *to = *in;
            to->sin_addr.s_addr = wl_link_local();
            to->sin_port = htons((u_short)port);
            return 1;
        }
    }
    return 0;
}

// Initial D 6, 7 and 8: the server list's addresses (UserDB, Match, Event, Ping, Echo, given by
// "get Server List" on :51783) are taken as the server writes them. ArcServer behind a public name
// writes its public address (203.0.113.1, say): a player on the shop's network then goes out and back in
// by the router, which most routers refuse (no NAT loopback): "DB Server Checked : NG", the card's
// createServerData lost, 5112. On the network module's ports (TCP 51783, 51784, 51882; UDP 51457,
// 51353, 51354; Initial D 6's and 7's own ports taken to them first, wl_system_port_map) any IPv4
// address other than TITLE_HOST's, private or public, is sent to TITLE_HOST.
// Left as they are: 0.0.0.0 (allnet_connect's own rule), 127.x (this PC's servers), the cabinet's
// network (the gateway's /24, 192.168.1.x by default), the shop's broadcast network 192.168.37.x
// and the other cabinets of LINK (wl_link_pc_of). to is filled and 1 returned when it is sent there
static volatile LONG g_listAddr; // the server list's address last sent to TITLE_HOST (network order)

static int module_port(unsigned short port) // network order
{
    switch (ntohs(port))
    {
    case 51783: case 51784: case 51882: case 51457: case 51353: case 51354:
        return 1;
    }
    return 0;
}

static int id_game(void) // Initial D 6, 7 or 8
{
    const char *game = wl_game_name();
    return game && (!strcmp(game, "initiald6") || !strcmp(game, "initiald7") || !strcmp(game, "initiald8"));
}

int wl_allnet_module_server(const sockaddr *a, int len, sockaddr_in *to)
{
    if (!a || len < (int)sizeof(sockaddr_in) || a->sa_family != AF_INET)
        return 0;
    if (!id_game())
        return 0;
    const sockaddr_in *in = (const sockaddr_in *)a;
    unsigned short port = wl_system_mapped_port(in->sin_port); // Initial D 6's and 7's ports: Initial D 8's
    if (!module_port(port))
        return 0;
    unsigned long titleIp = wl_allnet_artemis_ip();
    unsigned long ip = in->sin_addr.s_addr; // network order
    const unsigned char *b = (const unsigned char *)&ip;
    if (!titleIp || !ip || ip == titleIp || b[0] == 127 || ip == INADDR_BROADCAST)
        return 0;
    if (b[0] == 192 && b[1] == 168 && b[2] == 37)
        return 0;
    struct in_addr gw;
    if (inet_pton(AF_INET, g_router[0] ? g_router : "192.168.1.1", &gw) == 1 &&
        (ip & htonl(0xFFFFFF00u)) == (gw.s_addr & htonl(0xFFFFFF00u)))
        return 0;
    if (wl_link_count() && wl_link_pc_of(wl_link_to_real(ip)))
        return 0;
    *to = *in;
    to->sin_port = port;
    to->sin_addr.s_addr = titleIp;
    InterlockedExchange(&g_listAddr, (LONG)ip);
    static volatile LONG told;
    if (InterlockedIncrement(&told) <= 8)
    {
        const unsigned char *t = (const unsigned char *)&titleIp;
        wl_log("allnet: %u.%u.%u.%u:%u (the server list's address) -> %u.%u.%u.%u:%u, TITLE_HOST", b[0], b[1], b[2], b[3],
               ntohs(in->sin_port), t[0], t[1], t[2], t[3], ntohs(port));
    }
    return 1;
}

// TITLE_HOST's answer on those ports shown from the address the game sent to: "DB Server Checked"
// takes the 32 bytes of the echo (UDP 51784) only from the UserDB address of the list
static int(WSAAPI *orecvfrom)(SOCKET, char *, int, int, sockaddr *, int *);
static int WSAAPI allnet_recvfrom(SOCKET s, char *buf, int n, int flags, sockaddr *from, int *fromLen)
{
    int r = orecvfrom(s, buf, n, flags, from, fromLen);
    unsigned long listAddr = (unsigned long)g_listAddr;
    if (r >= 0 && listAddr && from && fromLen && *fromLen >= (int)sizeof(sockaddr_in) && from->sa_family == AF_INET)
    {
        sockaddr_in *in = (sockaddr_in *)from;
        if (in->sin_addr.s_addr == wl_allnet_artemis_ip() && module_port(in->sin_port))
            in->sin_addr.s_addr = listAddr;
    }
    return r;
}

static int(WSAAPI *oconnect)(SOCKET, const sockaddr *, int);
static int WSAAPI allnet_connect(SOCKET s, const sockaddr *a, int len)
{
    sockaddr_in rewritten, mapped;
    if (a && len >= (int)sizeof(sockaddr_in) && a->sa_family == AF_INET && wl_link_count() &&
        (((const sockaddr_in *)a)->sin_addr.s_addr & 0xFF) != 127) // 127.0.0.1: this cabinet's own servers
    {
        // Another cabinet of [Game.<name>] LINK (Initial D's shop battle): its PC, the port as it is
        // (the same game there, not the title host's servers)
        // The shop's server on a cabinet's PC (its own address, TITLE_HOST) stays the server's: routed below
        sockaddr_in peer = *(const sockaddr_in *)a;
        peer.sin_addr.s_addr = wl_link_to_real(peer.sin_addr.s_addr);
        if (wl_link_pc_of(peer.sin_addr.s_addr) && !wl_system_is_server(((const sockaddr_in *)a)->sin_addr.s_addr))
        {
            static volatile LONG told;
            char t[20];
            if (InterlockedIncrement(&told) <= 20)
                wl_log("allnet: connect cabinet %d of LINK (%s:%u)", wl_link_pc_of(peer.sin_addr.s_addr), wl_ip_text(peer.sin_addr.s_addr, t, sizeof t),
                       ntohs(peer.sin_port));
            return oconnect(s, (const sockaddr *)&peer, sizeof peer);
        }
    }
    if (a && len >= (int)sizeof(sockaddr_in) && a->sa_family == AF_INET)
    {
        const sockaddr_in *in = (const sockaddr_in *)a;
        // A port another game's server answers on (wl_system_port_map: Initial D 7's on Initial D 8's)
        unsigned short port = wl_system_mapped_port(in->sin_port);
        if (port != in->sin_port && in->sin_addr.s_addr)
        {
            mapped = *in;
            mapped.sin_port = port;
            static volatile LONG told;
            if (InterlockedIncrement(&told) <= 12)
                wl_log("allnet: connect port %u taken to %u", ntohs(in->sin_port), ntohs(port));
            a = (const sockaddr *)&mapped;
            in = &mapped;
        }
        // A socket with no address yet. ID8's shop database does this while "get Server List" is
        // waiting for the RSA hello: the port is still 0. Port 80 is the title HTTP server, which
        // never sends that hello, so certification times out and the cabinet shows 8303. The shop
        // database (initialD.ini STORE_DB_SERVER_PORT_TCP) is 51783. Other games keep port 80.
        if (in->sin_addr.s_addr == 0)
        {
            unsigned long titleIp = wl_allnet_artemis_ip();
            if (titleIp)
            {
                int shopDb = wl_game_name() && (!strcmp(wl_game_name(), "initiald8") || !strcmp(wl_game_name(), "initiald7"));
                rewritten = *in;
                rewritten.sin_family = AF_INET;
                rewritten.sin_addr.s_addr = titleIp;
                if (!rewritten.sin_port)
                    rewritten.sin_port = htons(shopDb ? 51783 : 80);
                static volatile LONG once;
                if (InterlockedIncrement(&once) <= 4)
                    wl_log("allnet: connect 0.0.0.0:0 -> Artemis :%u", ntohs(rewritten.sin_port));
                a = (const sockaddr *)&rewritten;
                len = (int)sizeof rewritten;
            }
        }
    }
    sockaddr_in to;
    if (wl_allnet_module_server(a, len, &to))
    {
        wl_link_server_used((const sockaddr *)&to, sizeof to);
        return oconnect(s, (const sockaddr *)&to, sizeof to);
    }
    if (to_server(a, len, &to, "connect"))
    {
        wl_link_server_used((const sockaddr *)&to, sizeof to);
        return oconnect(s, (const sockaddr *)&to, sizeof to);
    }
    wl_link_server_used(a, len);
    if (wl_link_one_pc() && a && len >= (int)sizeof(sockaddr_in) && a->sa_family == AF_INET &&
        ((const sockaddr_in *)a)->sin_addr.s_addr == htonl(INADDR_LOOPBACK))
    {
        // Several cabinets on one PC: 127.0.0.1 is this cabinet's 127.0.0.<k>, its own servers
        to = *(const sockaddr_in *)a;
        to.sin_addr.s_addr = wl_link_local();
        return oconnect(s, (const sockaddr *)&to, sizeof to);
    }
    return oconnect(s, a, len);
}

static int(WSAAPI *oWSAConnect)(SOCKET, const sockaddr *, int, LPWSABUF, LPWSABUF, LPQOS, LPQOS);
static int WSAAPI allnet_WSAConnect(SOCKET s, const sockaddr *a, int len, LPWSABUF callerData, LPWSABUF calleeData, LPQOS sqos, LPQOS gqos)
{
    sockaddr_in to;
    if (wl_allnet_module_server(a, len, &to) || to_server(a, len, &to, "WSAConnect"))
        return oWSAConnect(s, (const sockaddr *)&to, sizeof to, callerData, calleeData, sqos, gqos);
    return oWSAConnect(s, a, len, callerData, calleeData, sqos, gqos);
}

// ------------------------------------------------------------------------------
// The server
// ------------------------------------------------------------------------------

// A field of a form ("game_id=SDDS&ver=..."): its value, "" when absent
static void form_field(const char *form, const char *key, char *out, size_t size)
{
    size_t k = strlen(key);
    out[0] = 0;
    for (const char *p = form; p && *p; p = strchr(p, '&') ? strchr(p, '&') + 1 : NULL)
        if (!strncmp(p, key, k) && p[k] == '=')
        {
            size_t n = strcspn(p + k + 1, "&\r\n");
            snprintf(out, size, "%.*s", (int)n, p + k + 1);
            return;
        }
}

// A field's value replaced in a form of len bytes (room with its 0): its new length
static int form_set_field(char *form, int len, int room, const char *key, const char *value)
{
    size_t k = strlen(key);
    for (char *p = form; p && *p; p = strchr(p, '&') ? strchr(p, '&') + 1 : NULL)
        if (!strncmp(p, key, k) && p[k] == '=')
        {
            char *v = p + k + 1;
            int old = (int)strcspn(v, "&\r\n"), now = (int)strlen(value);
            if (len - old + now >= room)
                return len;
            memmove(v + now, v + old, (size_t)(len - (v + old - form)) + 1);
            memcpy(v, value, (size_t)now);
            return len - old + now;
        }
    return len;
}

static void send_all(SOCKET c, const char *data, int n)
{
    while (n > 0)
    {
        int sent = send(c, data, n, 0);
        if (sent <= 0)
            return;
        data += sent, n -= sent;
    }
}

static void respond(SOCKET c, int status, const char *headers, const char *body, int n)
{
    char head[512];
    int h = snprintf(head, sizeof head, "HTTP/1.1 %d %s\r\nContent-Length: %d\r\nConnection: close\r\n%s\r\n", status,
                     status == 200 ? "OK" : status == 404 ? "Not Found" : "Bad Request", n, headers ? headers : "");
    send_all(c, head, h);
    send_all(c, body, n);
}

static int title_forward(const char *method, const char *path, const char *body, int n, unsigned char *out, int room);

// ALL.Net's servlets: PowerOn, the authentication, and DownloadOrder, the network delivery's
// question (nothing to download: uri=null)
static void allnet_servlet(SOCKET c, const char *what, const char *body, int n, int dfi)
{
    static unsigned char packed[8192], form[8192];
    int len;
    EnterCriticalSection(&g_inflateLock);
    if (dfi)
    {
        int z = base64_decode(body, n, packed, sizeof packed);
        len = inflate_zlib(packed, z, form, sizeof form - 1);
    }
    else
    {
        len = n < (int)sizeof form - 1 ? n : (int)sizeof form - 1;
        memcpy(form, body, len);
    }
    if (len < 0)
    {
        LeaveCriticalSection(&g_inflateLock);
        wl_log("allnet: %s: the request's body is not zlib (%d bytes)", what, n);
        respond(c, 400, NULL, "", 0);
        return;
    }
    form[len] = 0;
    char serial[32], token[32], gameId[16];
    form_field((char *)form, "serial", serial, sizeof serial);
    // KEYCHIP (game.h): the serial the server is sent (its 11 characters), whatever keychip the game
    // has; the local answers keep the game's
    if (const char *keychip = wl_keychip_short())
        len = form_set_field((char *)form, len, sizeof form, "serial", keychip);
    form_field((char *)form, "token", token, sizeof token);
    form_field((char *)form, "game_id", gameId, sizeof gameId);
    wl_log("allnet: %s: %s", what, (char *)form);
    LeaveCriticalSection(&g_inflateLock);

    char text[2048];
    int tn;
    if (!strcmp(what, "PowerOn"))
    {
        title_from_options();
        // Artemis: forward the decoded form (plain), patch empty Id8 uri, then DFI-wrap for the game.
        if (title_artemis())
        {
            unsigned char ans[2048];
            int an = title_forward("POST", "/sys/servlet/PowerOn", (const char *)form, len, ans, sizeof ans - 1);
            if (an > 0)
            {
                ans[an] = 0;
                char *p = (char *)ans;
                while (an > 0 && (p[an - 1] == '\n' || p[an - 1] == '\r'))
                    p[--an] = 0;
                char *u = strstr(p, "uri=");
                int uriEmpty = !u || u[4] == '&' || u[4] == 0;
                char *h = strstr(p, "host=");
                int hostEmpty = !h || h[5] == '&' || h[5] == 0;
                if (uriEmpty || hostEmpty)
                {
                    char fixed[2048];
                    if (uriEmpty)
                    {
                        char *stat = strstr(p, "stat=");
                        char *amp = stat ? strchr(stat, '&') : NULL;
                        if (amp)
                            snprintf(fixed, sizeof fixed, "%.*s&uri=http://%s/%s", (int)(amp - p), p, g_titleUri, amp);
                        else if (stat)
                            snprintf(fixed, sizeof fixed, "%s&uri=http://%s/", p, g_titleUri);
                        else
                            snprintf(fixed, sizeof fixed, "uri=http://%s/&%s", g_titleUri, p);
                    }
                    else
                        snprintf(fixed, sizeof fixed, "%s", p);
                    if (hostEmpty || !strstr(fixed, "host=") || (strstr(fixed, "host=") && strstr(fixed, "host=")[5] == '&'))
                    {
                        size_t L = strlen(fixed);
                        snprintf(fixed + L, sizeof fixed - L, "&host=%s", g_titleUri);
                    }
                    tn = snprintf(text, sizeof text, "%s\n", fixed);
                }
                else
                    tn = snprintf(text, sizeof text, "%s\n", p);
                wl_log("allnet: PowerOn from Artemis (%d bytes), answered %d", an, tn);
                goto poweron_send;
            }
            wl_log("allnet: PowerOn Artemis forward failed, local answer");
        }
        // The PC's own time zone and time
        TIME_ZONE_INFORMATION tz;
        DWORD dst = GetTimeZoneInformation(&tz);
        long bias = -(tz.Bias + (dst == TIME_ZONE_ID_DAYLIGHT ? tz.DaylightBias : 0));
        SYSTEMTIME t;
        GetSystemTime(&t);
        // Initial D Zero (SDDF): no uri, the host is its UserDB's host:port (Artemis's titles/idz,
        // USERDB_PORT, 10000 by default), which the game and its server box join
        char uri[64], host[80];
        snprintf(uri, sizeof uri, "%s", g_titleUri);
        snprintf(host, sizeof host, "%s", g_titleUri);
        if (!strcmp(gameId, "SDDF") && title_artemis())
        {
            char portStr[WL_OPTION_VALUE_SIZE];
            wl_game_option("USERDB_PORT", portStr, sizeof portStr);
            int port = atoi(portStr);
            uri[0] = 0;
            snprintf(host, sizeof host, "%s:%d", g_titleUri, port > 0 && port < 65536 ? port : 10000);
        }
        tn = snprintf(text, sizeof text,
                      "stat=1&uri=%s&host=%s&place_id=0123&name=windowsloader&nickname=windowsloader&region0=1&region_name0=W&"
                      "region_name1=&region_name2=&region_name3=&country=JPN&allnet_id=456&client_timezone=%c%02ld%02ld&"
                      "utc_time=%04u-%02u-%02uT%02u:%02u:%02uZ&setting=1&res_ver=3&token=%s\n",
                      uri, host, bias < 0 ? '-' : '+', labs(bias) / 60, labs(bias) % 60, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute,
                      t.wSecond, token);
    poweron_send:;
    }
    else
        tn = snprintf(text, sizeof text, "stat=1&serial=%s&uri=null\n", serial);
    wl_log("allnet: %s answered: %.*s", what, tn - 1, text);
    if (!dfi)
    {
        respond(c, 200, "Content-Type: text/plain\r\n", text, tn);
        return;
    }
    // The base64 in lines, each ended by CR LF (the library decodes it line by line and wants one,
    // +0x36c7cf: "Auth Response Format Error" otherwise)
    static char encoded[4096];
    EnterCriticalSection(&g_inflateLock);
    int z = deflate_zlib((const unsigned char *)text, tn, packed, sizeof packed);
    int en = base64_encode(packed, z, encoded, sizeof encoded - 2);
    encoded[en++] = '\r', encoded[en++] = '\n';
    respond(c, 200, "Content-Type: text/plain\r\nPragma: DFI\r\n", encoded, en);
    LeaveCriticalSection(&g_inflateLock);
}

// ------------------------------------------------------------------------------
// The title server, in the game's process: its library (abaasgs) posts to "http://" uri ":80" path
// a body of 16 bytes of header (01 01, a status, big-endian, the game's ID, 8 random bytes: also the
// IV) and AES-256-CBC(zlib(JSON)), PKCS#7, with a key it makes of the title's key; the answers are
// the same (+0x26443e0: the header checked, the rest decrypted then uncompressed). The key is the
// one the game gives BCrypt (BCryptGenerateSymmetricKey), taken there
// ------------------------------------------------------------------------------

static unsigned char g_aesKey[32];
static volatile LONG g_aesKeyKnown;

typedef LONG(WINAPI *BCryptOpen)(void **, LPCWSTR, LPCWSTR, ULONG);
typedef LONG(WINAPI *BCryptSetProp)(void *, LPCWSTR, unsigned char *, ULONG, ULONG);
typedef LONG(WINAPI *BCryptGenKey)(void *, void **, unsigned char *, ULONG, unsigned char *, ULONG, ULONG);
typedef LONG(WINAPI *BCryptCrypt)(void *, unsigned char *, ULONG, void *, unsigned char *, ULONG, unsigned char *, ULONG, ULONG *, ULONG);
typedef LONG(WINAPI *BCryptDestroy)(void *);

static BCryptGenKey oBCryptGenerateSymmetricKey;
static LONG WINAPI title_BCryptGenerateSymmetricKey(void *alg, void **key, unsigned char *object, ULONG objectSize, unsigned char *secret, ULONG n,
                                                    ULONG flags)
{
    if (secret && (n == 16 || n == 24 || n == 32))
    {
        char hex[65];
        int hn = n < 32 ? (int)n : 32;
        for (int i = 0; i < hn; i++)
            snprintf(hex + i * 2, 3, "%02X", secret[i]);
        static volatile LONG logged;
        if (InterlockedIncrement(&logged) <= 8)
            wl_log("allnet: BCryptGenerateSymmetricKey AES-%u %s", n * 8, hex);
        static volatile LONG taken;
        if (n == sizeof g_aesKey && !InterlockedExchange(&taken, 1))
        {
            memcpy(g_aesKey, secret, sizeof g_aesKey);
            InterlockedExchange(&g_aesKeyKnown, 1); // last: the server's threads use the key once it is said known
        }
    }
    return oBCryptGenerateSymmetricKey(alg, key, object, objectSize, secret, n, flags);
}

// AES-256-CBC with that key, n a multiple of 16, no padding added; 0 when done
static int aes_cbc(int encrypt, const unsigned char iv[16], const unsigned char *in, ULONG n, unsigned char *out)
{
    static BCryptOpen open_;
    static BCryptSetProp setProperty;
    static BCryptGenKey generateKey;
    static BCryptCrypt encrypt_, decrypt_;
    static BCryptDestroy destroyKey;
    static void *alg;
    if (!alg)
    {
        HMODULE bcrypt = LoadLibraryW(L"bcrypt.dll");
        open_ = (BCryptOpen)GetProcAddress(bcrypt, "BCryptOpenAlgorithmProvider");
        setProperty = (BCryptSetProp)GetProcAddress(bcrypt, "BCryptSetProperty");
        generateKey = (BCryptGenKey)GetProcAddress(bcrypt, "BCryptGenerateSymmetricKey");
        encrypt_ = (BCryptCrypt)GetProcAddress(bcrypt, "BCryptEncrypt");
        decrypt_ = (BCryptCrypt)GetProcAddress(bcrypt, "BCryptDecrypt");
        destroyKey = (BCryptDestroy)GetProcAddress(bcrypt, "BCryptDestroyKey");
        static wchar_t cbc[] = L"ChainingModeCBC";
        if (!open_ || open_(&alg, L"AES", NULL, 0) || setProperty(alg, L"ChainingMode", (unsigned char *)cbc, sizeof cbc, 0))
        {
            alg = NULL;
            return -1;
        }
    }
    void *key = NULL;
    if (!g_aesKeyKnown || generateKey(alg, &key, NULL, 0, g_aesKey, sizeof g_aesKey, 0))
        return -1;
    unsigned char ivCopy[16];
    memcpy(ivCopy, iv, 16);
    ULONG done = 0;
    LONG r = (encrypt ? encrypt_ : decrypt_)(key, (unsigned char *)in, n, NULL, ivCopy, 16, out, n, &done, 0);
    destroyKey(key);
    return r || done != n ? -1 : 0;
}

// A request's JSON, its length; -1 when it is not one
static int title_decode(const unsigned char *body, int n, char *json, int room)
{
    if (n < 32 || (n - 16) % 16)
        return -1;
    unsigned char *plain = (unsigned char *)malloc(n);
    int len = -1;
    if (plain && !aes_cbc(0, body, body + 16, n - 16, plain))
    {
        int pad = plain[n - 17];
        if (pad >= 1 && pad <= 16)
        {
            EnterCriticalSection(&g_inflateLock);
            len = inflate_zlib(plain, n - 16 - pad, (unsigned char *)json, room - 1);
            LeaveCriticalSection(&g_inflateLock);
        }
    }
    free(plain);
    if (len >= 0)
        json[len] = 0;
    return len;
}

// An answer: its header, 01 01, the status (0), the JSON's CRC-32 and its length, big-endian (the
// library checks both, +0x264478a: -8 otherwise), 4 bytes more, then the JSON, if any, packed
static int title_encode_v(const unsigned char *request, const char *json, unsigned char *out, int room, unsigned char v0, unsigned char v1)
{
    unsigned char *head = out;
    int n = json ? (int)strlen(json) : 0;
    unsigned crc = wl_crc32(json, n);
    head[0] = v0, head[1] = v1, head[2] = 0, head[3] = 0;
    for (int i = 0; i < 4; i++)
    {
        head[4 + i] = (unsigned char)(crc >> (24 - 8 * i));
        head[8 + i] = (unsigned char)((unsigned)n >> (24 - 8 * i));
        head[12 + i] = (unsigned char)(GetTickCount() * 7 + rand() + i);
    }
    if (!json)
        return 16;
    unsigned char *packed = (unsigned char *)malloc(n + 64 + 5 * (n / 65535 + 1));
    int z = packed ? deflate_zlib((const unsigned char *)json, n, packed, n + 64 + 5 * (n / 65535 + 1)) : -1;
    int pad = z >= 0 ? 16 - z % 16 : 0;
    int total = -1;
    if (z >= 0 && 16 + z + pad <= room)
    {
        memset(packed + z, pad, pad);
        if (!aes_cbc(1, head, packed, z + pad, out + 16))
            total = 16 + z + pad;
    }
    free(packed);
    return total;
}

// The game title server's answers: format 01 01
static int title_encode(const unsigned char *request, const char *json, unsigned char *out, int room)
{
    return title_encode_v(request, json, out, room, 1, 1);
}

static int json_int_field(const char *json, const char *key)
{
    if (!json || !key)
        return 0;
    char pat[64];
    snprintf(pat, sizeof pat, "\"%s\"", key);
    const char *p = strstr(json, pat);
    if (!p)
        return 0;
    p = strchr(p + (int)strlen(pat), ':');
    if (!p)
        return 0;
    p++;
    while (*p == ' ' || *p == '"')
        p++;
    return atoi(p);
}

static void swdc_user_path(int user_id, wchar_t *out, size_t size)
{
    wchar_t dir[MAX_PATH] = L"";
    HMODULE dll = GetModuleHandleA("windowsloader64.dll");
    if (!dll)
        dll = GetModuleHandleA("windowsloader.dll");
    if (dll)
        GetModuleFileNameW(dll, dir, MAX_PATH);
    wchar_t *slash = wcsrchr(dir, L'\\');
    if (slash)
        slash[1] = 0;
    else
        wcscpy_s(dir, MAX_PATH, L".\\");
    _snwprintf_s(out, size, _TRUNCATE, L"%sswdc-user-%d.json", dir, user_id);
}

static void swdc_user_store(int user_id, const char *json, int n)
{
    if (user_id <= 0 || !json || n <= 0)
        return;
    wchar_t beside[MAX_PATH], buf[MAX_PATH * 2];
    swdc_user_path(user_id, beside, MAX_PATH);
    const wchar_t *at = wl_files_write_path(beside, buf, MAX_PATH * 2); // the write folder's, when there is one
    char path[MAX_PATH * 4];
    wl_u8(at, path, sizeof path);
    HANDLE f = CreateFileW(at, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
    {
        wl_log("allnet: could not write %s", path);
        return;
    }
    DWORD w = 0;
    WriteFile(f, json, (DWORD)n, &w, NULL);
    CloseHandle(f);
    wl_log("allnet: stored SWDC user %d (%d bytes) in %s", user_id, n, path);
}

static int swdc_user_load(int user_id, char *json, int room)
{
    if (user_id <= 0)
        return -1;
    wchar_t beside[MAX_PATH], buf[MAX_PATH * 2];
    swdc_user_path(user_id, beside, MAX_PATH);
    HANDLE f = CreateFileW(wl_files_read_path(beside, buf, MAX_PATH * 2), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return -1;
    DWORD n = 0;
    BOOL ok = ReadFile(f, json, (DWORD)(room - 1), &n, NULL);
    CloseHandle(f);
    if (!ok || n <= 0)
        return -1;
    json[n] = 0;
    return (int)n;
}

static int title_forward(const char *method, const char *path, const char *body, int n, unsigned char *out, int room)
{
    unsigned long ip = aime_artemis_ip();
    if (!ip)
        return -1;
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET)
        return -1;
    DWORD ms = 8000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (char *)&ms, sizeof ms);
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (char *)&ms, sizeof ms);
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = ip;
    int dstPort = g_titleHostPort > 0 ? g_titleHostPort : 80;
    a.sin_port = htons((u_short)dstPort);
    int(WSAAPI * con)(SOCKET, const sockaddr *, int) = oconnect ? oconnect : connect;
    if (con(s, (const sockaddr *)&a, sizeof a))
    {
        wl_log("allnet: Artemis proxy connect %s:%d failed (%d)", g_titleUri, dstPort, WSAGetLastError());
        closesocket(s);
        return -1;
    }
    char head[512];
    int hn = snprintf(head, sizeof head,
                      "%s %s HTTP/1.1\r\nHost: %s\r\nContent-Type: application/octet-stream\r\n"
                      "Content-Length: %d\r\nConnection: close\r\n\r\n",
                      method && *method ? method : "POST", path, g_titleUri, n);
    send_all(s, head, hn);
    if (n > 0)
        send_all(s, body, n);
    char *buf = (char *)malloc(1 << 20);
    int len = 0;
    if (buf)
    {
        for (;;)
        {
            int r = recv(s, buf + len, (1 << 20) - 1 - len, 0);
            if (r <= 0)
                break;
            len += r;
            if (len >= (1 << 20) - 1)
                break;
        }
        buf[len] = 0;
    }
    closesocket(s);
    int copied = -1;
    if (buf && len > 0)
    {
        char *hdr = strstr(buf, "\r\n\r\n");
        if (hdr)
        {
            int bodyOff = (int)(hdr - buf) + 4;
            int bn = len - bodyOff;
            if (bn >= 0 && bn <= room)
            {
                memcpy(out, buf + bodyOff, bn);
                copied = bn;
            }
            else if (bn > room)
                wl_log("allnet: Artemis proxy answer too large (%d)", bn);
        }
        else
            wl_log("allnet: Artemis proxy: no HTTP body (%d bytes)", len);
    }
    free(buf);
    return copied;
}

// The keys of a request's "free_buckets": {"keys": [...]}, each in turn
static const char *next_key(const char *p, char *key, size_t size)
{
    p = strchr(p, '"');
    if (!p || *p == ']')
        return NULL;
    const char *end = strchr(p + 1, '"');
    if (!end)
        return NULL;
    snprintf(key, size, "%.*s", (int)(end - p - 1), p + 1);
    return end + 1;
}

// The title data the server has, by key: a JSON string each. A simple value as Unreal writes it (the
// game gives it to the property's ImportText, +0x4370f0); a structure's, a JSON object written in
// that string (ParseJsonDataResponseImpl), each of its values a string too, given to ImportText
// ("1", not 1, which it reads "1.0"), its arrays [1,2]: the game turns the answer's [ ] into ( ),
// then "rounds":(1) into "rounds":"(1)". The times: Unix time, seconds (UTC, +0x32afdb). With
// these the game plays a guest's race; the others are left out (the game takes them as unset)
static const struct
{
    const char *key, *value;
} g_titleData[] = {
    // NetSeasonSettingData: id, year, no, primary_year, primary_no, time_start and time_end (2018-01-01
    // to 2037-12-31), rounds and primary_rounds (int arrays, at least one round: the game reads the
    // first, +0x30f7ee)
    {"season_setting", "\"{\\\"id\\\":\\\"1\\\",\\\"year\\\":\\\"2018\\\",\\\"no\\\":\\\"1\\\",\\\"primary_year\\\":\\\"2018\\\","
                       "\\\"primary_no\\\":\\\"1\\\",\\\"time_start\\\":\\\"1514764800\\\",\\\"time_end\\\":\\\"2145916799\\\","
                       "\\\"rounds\\\":[1],\\\"primary_rounds\\\":[1]}\""},
    // NetSeasonTitleData: the season's names
    {"season_title", "\"{\\\"title\\\":\\\"windowsloader\\\",\\\"primary_title\\\":\\\"windowsloader\\\"}\""},
    // NetSeasonRecommendSettingData: scale_percent, update_time (the time sale's period, 1 to 99: the
    // game divides by it, +0x3949f2)
    {"season_recommend_setting", "\"{\\\"scale_percent\\\":\\\"100\\\",\\\"update_time\\\":\\\"24\\\"}\""},
    // NetEventSettingBaseData: id, year, rounds, primary_rounds, grid_sort_rule, car_class,
    // team_category, teams_num, is_close (at least one round as well: the game reads the first,
    // +0x30f7f5)
    {"event_setting1", "\"{\\\"id\\\":\\\"1\\\",\\\"year\\\":\\\"2018\\\",\\\"rounds\\\":[1],\\\"primary_rounds\\\":[1],"
                       "\\\"grid_sort_rule\\\":\\\"0\\\",\\\"car_class\\\":\\\"0\\\",\\\"team_category\\\":\\\"0\\\","
                       "\\\"teams_num\\\":\\\"0\\\",\\\"is_close\\\":\\\"1\\\"}\""},
    {"matching_server_allnet", "\"127.0.0.1\""},
    {"matching_server_allnet_v105", "\"127.0.0.1\""},
    {"matching_server_allnet_v220", "\"127.0.0.1\""},
    {"matching_server_local", "\"127.0.0.1\""},
    {"matching_server_develop", "\"127.0.0.1\""},
    {"ssd_enalbe_player_data_client_conversion", "\"1\""},
    {"s000_setting", "\"{\\\"id\\\":\\\"1\\\",\\\"year\\\":\\\"2018\\\",\\\"no\\\":\\\"1\\\",\\\"primary_year\\\":\\\"2018\\\","
                     "\\\"primary_no\\\":\\\"1\\\",\\\"time_start\\\":\\\"1514764800\\\",\\\"time_end\\\":\\\"2145916799\\\","
                     "\\\"rounds\\\":[1],\\\"primary_rounds\\\":[1]}\""},
    {"s000_title", "\"{\\\"title\\\":\\\"windowsloader\\\",\\\"primary_title\\\":\\\"windowsloader\\\"}\""},
    {"s000_t000_result", "\"{}\""},
    {"s000_t303_result", "\"{}\""},
    {"s000_t087_result", "\"{}\""},
};

static void title_server(SOCKET c, const char *method, const char *path, const char *headers, const char *body, int n)
{
    static char json[1 << 18];
    static CRITICAL_SECTION lock;
    static INIT_ONCE once = INIT_ONCE_STATIC_INIT; // two connections may come first together
    struct Made
    {
        static BOOL CALLBACK lock_made(PINIT_ONCE, PVOID what, PVOID *)
        {
            InitializeCriticalSection((CRITICAL_SECTION *)what);
            return TRUE;
        }
    };
    InitOnceExecuteOnce(&once, Made::lock_made, &lock, NULL);
    EnterCriticalSection(&lock);
    int len = title_decode((const unsigned char *)body, n, json, sizeof json);
    int interesting = path && (strstr(path, "/api/user") || strstr(path, "/api/data/save") || strstr(path, "/api/data/load"));
    static volatile LONG logged;
    int log = interesting || InterlockedIncrement(&logged) <= 60;
    if (log)
        wl_log("allnet: title server: %s %s, %d bytes: %.*s", method, path, n, len > 0 ? (len < 800 ? len : 800) : 0, len > 0 ? json : "");
    int user_id = len > 0 ? json_int_field(json, "user_id") : 0;
    if (len > 0 && path && (strstr(path, "/api/user/save") || strstr(path, "/api/data/save")) && user_id > 0)
        swdc_user_store(user_id, json, len);

    static unsigned char out[1 << 18];
    int on = -1;
    if (title_artemis())
    {
        on = title_forward(method, path, body, n, out, sizeof out);
        if (on >= 0)
            wl_log("allnet: Artemis proxy %s -> %d bytes", path, on);
        // The answer goes to the game as Artemis wrote it, encrypted: the profile is Artemis's to keep
        // right, nothing of it is read or repaired here.
    }
    if (on < 0)
    {
        static char answer[1 << 18]; // a profile as large as the request that saved it
        const char *reply = NULL;
        if (path && !strcmp(path, "/api/user/load") && user_id > 0)
        {
            int sn = swdc_user_load(user_id, answer, sizeof answer);
            if (sn > 0)
                reply = answer;
        }
        else if (path && !strcmp(path, "/api/data/load") && len > 0 && strstr(json, "\"free_buckets\""))
        {
            int a = snprintf(answer, sizeof answer, "{\"free_buckets\":{");
            const char *p = strstr(json, "\"keys\"");
            p = p ? strchr(p, '[') : NULL;
            char key[128];
            int first = 1;
            while (p && (p = next_key(p, key, sizeof key)) != NULL)
                for (int i = 0; i < (int)(sizeof g_titleData / sizeof g_titleData[0]); i++)
                    if (!strcmp(key, g_titleData[i].key) && a < (int)sizeof answer - 2)
                    {
                        a += snprintf(answer + a, sizeof answer - a, "%s\"%s\":%s", first ? "" : ",", key, g_titleData[i].value);
                        first = 0;
                    }
            snprintf(answer + a, sizeof answer - a, "}}");
            reply = answer;
        }
        else if (path && !strcmp(path, "/api/ranking/list"))
            reply = "{\"rankings\":[]}";
        on = n >= 16 ? title_encode((const unsigned char *)body, reply, out, sizeof out) : -1;
        if (log)
            wl_log("allnet: title server answered %s: %.300s", path, reply ? reply : "(the header only)");
    }
    LeaveCriticalSection(&lock);
    if (on < 0)
    {
        wl_log("allnet: title server: %s not answered (no key yet, or not its format)", path);
        respond(c, 400, NULL, "", 0);
        return;
    }
    respond(c, 200, "Content-Type: application/octet-stream\r\n", (const char *)out, on);
}

static const char *header_value(const char *headers, const char *name, char *out, size_t size)
{
    out[0] = 0;
    size_t k = strlen(name);
    for (const char *p = headers; p && *p; p = strstr(p, "\r\n") ? strstr(p, "\r\n") + 2 : NULL)
        if (!_strnicmp(p, name, k) && p[k] == ':')
        {
            const char *v = p + k + 1;
            while (*v == ' ')
                v++;
            snprintf(out, size, "%.*s", (int)strcspn(v, "\r\n"), v);
            return out;
        }
    return out;
}

// ------------------------------------------------------------------------------
// The Aime server ("AimeDB", aime.naominet.jp:22345, amdaemon's connections to 192.0.2.1:22345 sent to
// 127.0.0.1:40182): packets AES-128-ECB with the key "Copyright(C)SEGA", a header of 32 bytes (A13E,
// the protocol's version, the command, the packet's length, a status, the game, the shop, the
// keychip), as ARTEMiS's core/aimedb.py has them (its fields, not its code). Each command is answered
// by the next one (64 hello: 65), status 1; without Artemis every card is user 7
// ------------------------------------------------------------------------------


// AES-128-ECB with that key, n a multiple of 16; 0 when done
static int aes_ecb(int encrypt, const unsigned char *in, ULONG n, unsigned char *out)
{
    static BCryptCrypt encrypt_, decrypt_;
    static void *key;
    if (!key)
    {
        HMODULE bcrypt = LoadLibraryW(L"bcrypt.dll");
        BCryptOpen open_ = (BCryptOpen)GetProcAddress(bcrypt, "BCryptOpenAlgorithmProvider");
        BCryptSetProp setProperty = (BCryptSetProp)GetProcAddress(bcrypt, "BCryptSetProperty");
        BCryptGenKey generateKey = (BCryptGenKey)GetProcAddress(bcrypt, "BCryptGenerateSymmetricKey");
        encrypt_ = (BCryptCrypt)GetProcAddress(bcrypt, "BCryptEncrypt");
        decrypt_ = (BCryptCrypt)GetProcAddress(bcrypt, "BCryptDecrypt");
        static wchar_t ecb[] = L"ChainingModeECB";
        static unsigned char secret[] = "Copyright(C)SEGA";
        void *alg = NULL, *k = NULL;
        if (!open_ || open_(&alg, L"AES", NULL, 0) || setProperty(alg, L"ChainingMode", (unsigned char *)ecb, sizeof ecb, 0) ||
            generateKey(alg, &k, NULL, 0, secret, 16, 0))
            return -1;
        key = k;
    }
    ULONG done = 0;
    LONG r = (encrypt ? encrypt_ : decrypt_)(key, (unsigned char *)in, n, NULL, NULL, 0, out, n, &done, 0);
    return r || done != n ? -1 : 0;
}

static int recv_all(SOCKET c, unsigned char *p, int n)
{
    for (int got = 0; got < n;)
    {
        int r = recv(c, (char *)p + got, n - got, 0);
        if (r <= 0)
            return -1;
        got += r;
    }
    return 0;
}

// SWDC (SDDS) takes a user id under 10 for a dummy player (Todoroki +0x401981 and 8 more places:
// cmp [id], 0xa): KeepPlay then ends the session at once, and GameOver skips the save ("Not Login!").
// Its Aime users are given to it as Artemis's id plus this base; the swdc title module of Artemis
// takes it back off (titles/swdc/const.py, USER_ID_BASE), so the profile stays the aime_user's.
#define SWDC_USER_ID_BASE 100000000

// The card's lookup or registration asked of Artemis's Aimedb (TITLE_SERVER=ARTEMIS): the user id
// it gives, -1 for a card it does not know, -2 when it could not be asked. Only these commands go
// there: hello and campaigns stay on this PC (forwarded, amdaemon closes the reader: "Aime under
// maintenance"), and each goes on a connection of its own.
static int aime_artemis_user(const unsigned char *q, int length, unsigned char *answer, int *answerLength)
{
    *answerLength = 0;
    unsigned long ip = title_artemis() ? aime_artemis_ip() : 0;
    if (!ip || length < 0x30 || length > 0x200)
        return -2;
    unsigned char packet[0x200], a[0x200];
    if (aes_ecb(1, q, (ULONG)length, packet))
        return -2;
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET)
        return -2;
    DWORD ms = 5000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (char *)&ms, sizeof ms);
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (char *)&ms, sizeof ms);
    sockaddr_in to = {};
    to.sin_family = AF_INET;
    to.sin_addr.s_addr = ip;
    to.sin_port = htons(22345);
    int(WSAAPI * con)(SOCKET, const sockaddr *, int) = oconnect ? oconnect : connect;
    int uid = -2;
    if (!con(s, (const sockaddr *)&to, sizeof to) && (send_all(s, (const char *)packet, length), 1) &&
        !recv_all(s, packet, 16) && !aes_ecb(0, packet, 16, a) && a[0] == 0x3E && a[1] == 0xA1)
    {
        int n = a[6] | a[7] << 8;
        if (n >= 0x24 && n <= (int)sizeof a && n % 16 == 0 && !recv_all(s, packet + 16, n - 16) &&
            !aes_ecb(0, packet + 16, n - 16, a + 16))
        {
            memcpy(&uid, a + 0x20, 4);
            memcpy(answer, a, n);
            *answerLength = n;
        }
    }
    closesocket(s);
    return uid;
}

// A request's answer, its length; 0 for none (goodbye)
static int aime_answer(const unsigned char *q, unsigned char *a)
{
    int cmd = q[4] | q[5] << 8, code = cmd + 1, length = 0x20;
    switch (cmd)
    {
    case 0x01: // FeliCa lookup: index 0, no access code
        code = 0x03, length = 0x30;
        break;
    case 0x02: // FeliCa registration
        code = 0x03, length = 0x30;
        break;
    case 0x04: // lookup by access code
    case 0x05: // registration
        code = 0x06, length = 0x130;
        break;
    case 0x0B: // campaigns: none
        length = 0x200;
        break;
    case 0x0D: // campaign cleared
        length = 0x50;
        break;
    case 0x0F: // lookup (extended)
        length = 0x130;
        break;
    case 0x11: // FeliCa lookup (extended)
        length = 0x140;
        break;
    case 0x13: // the extended log (amdaemon of Initial D THE ARCADE 3.21): 20 results, then 12 bytes;
        length = 0x40; // with the header alone amdaemon calls the Aime server offline, and the game goes offline
        break;
    case 0x66: // goodbye
        return 0;
    default: // 07 and 09 logs, 64 hello: the header only
        break;
    }
    memset(a, 0, length);
    a[0] = 0x3E, a[1] = 0xA1;
    a[2] = q[2], a[3] = q[3]; // the protocol's version, the request's
    a[4] = (unsigned char)code, a[5] = (unsigned char)(code >> 8);
    a[6] = (unsigned char)length, a[7] = (unsigned char)(length >> 8);
    a[8] = 1;                       // status: done
    memcpy(a + 10, q + 10, 6 + 4 + 12); // the game, the shop, the keychip
    if (cmd == 0x13)
        memset(a + 0x20, 1, 20); // each log: taken
    int forwarded = 0;
    if (cmd == 0x01 || cmd == 0x02 || cmd == 0x04 || cmd == 0x05 || cmd == 0x0F || cmd == 0x11)
    {
        // The card's aime_user is Artemis's (TITLE_SERVER=ARTEMIS); without Artemis, user 7 for every
        // card. A card Artemis does not know: -1, and amdaemon then registers it (05).
        // Artemis's whole answer is passed on: a FeliCa's lookup (01, 11) carries the access code
        // Artemis makes of its IDm, which amdaemon then registers (05); left at zero, amdaemon would
        // register 00000000000000000000, which Artemis refuses
        int qLength = q[6] | q[7] << 8, artemisLength = 0;
        static unsigned char artemis[0x200];
        int uid = aime_artemis_user(q, qLength, artemis, &artemisLength);
        int asked = uid != -2;
        if (asked && artemisLength == length)
        {
            memcpy(a + 0x20, artemis + 0x20, length - 0x20);
            a[8] = artemis[8]; // its status
            forwarded = 1;
        }
        if (cmd == 0x01 || cmd == 0x02) // their body: the FeliCa's index, then its access code; no user id
        {
            if (forwarded)
            {
                char ac[21];
                for (int i = 0; i < 10; i++)
                    snprintf(ac + i * 2, 3, "%02X", a[0x24 + i]);
                wl_log("allnet: aime: FeliCa %s cmd %02x -> access code %s (Artemis)", cmd == 0x02 ? "register" : "lookup", cmd, ac);
            }
            return length;
        }
        if (!asked)
            uid = title_artemis() ? -1 : 7;
        int game = !memcmp(q + 10, "SDDS", 4) && uid > 0;
        if (game)
            uid += SWDC_USER_ID_BASE;
        memcpy(a + 0x20, &uid, 4);
        char ac[21] = "";
        if (cmd == 0x11 && forwarded)
            for (int i = 0; i < 10; i++)
                snprintf(ac + i * 2, 3, "%02X", a[0x2C + i]);
        wl_log("allnet: aime: %s cmd %02x -> user_id %d%s%s%s", cmd == 0x05 ? "register" : "lookup", cmd, uid,
               !asked ? (title_artemis() ? " (Artemis Aimedb did not answer)" : "") : game ? " (Artemis's + SWDC base)" : " (Artemis)",
               ac[0] ? ", access code " : "", ac);
    }
    if (cmd == 0x11 && !forwarded)
        memset(a + 0x24, 0xFF, 8); // its relations: -1
    return length;
}

static DWORD WINAPI aime_connection(void *arg)
{
    SOCKET c = (SOCKET)arg;
    wl_busy_enter();
    unsigned char q[0x1000], a[0x200], packet[0x200];
    for (;;)
    {
        if (recv_all(c, packet, 16) || aes_ecb(0, packet, 16, q))
        {
            wl_log("allnet: aime: header decrypt failed");
            break;
        }
        if (q[0] != 0x3E || q[1] != 0xA1)
        {
            wl_log("allnet: aime: bad magic %02x %02x (not A13E)", q[0], q[1]);
            break;
        }
        int length = q[6] | q[7] << 8;
        if (length < 0x20 || length > (int)sizeof q || length % 16 || recv_all(c, q + 16, length - 16) ||
            aes_ecb(0, q + 16, length - 16, q + 16))
        {
            wl_log("allnet: aime: body decrypt failed (len=%d cmd=%02x)", length, q[4] | q[5] << 8);
            break;
        }
        // KEYCHIP (game.h): the header's keychip (11 characters and a 0) the server is told
        if (const char *keychip = wl_keychip_short())
        {
            memset(q + 20, 0, 12);
            memcpy(q + 20, keychip, 11);
        }
        static volatile LONG logged;
        if (InterlockedIncrement(&logged) <= 40)
            wl_log("allnet: aime: command %02x (%d bytes), game %.6s, keychip %.12s", q[4] | q[5] << 8, length, q + 10, q + 20);
        int n = aime_answer(q, a);
        if (!n || aes_ecb(1, a, n, packet))
            break;
        send_all(c, (const char *)packet, n);
    }
    shutdown(c, SD_SEND);
    closesocket(c);
    wl_busy_leave();
    return 0;
}

static DWORD WINAPI aime_server(void *unused)
{
    wl_busy_enter();
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_port = htons(AIME_PORT);
    a.sin_addr.s_addr = wl_link_local();
    if (s == INVALID_SOCKET || bind(s, (const sockaddr *)&a, sizeof a) || listen(s, 16))
    {
        wl_log("allnet: the Aime server could not listen on 127.0.0.1:%d (error %d)", AIME_PORT, WSAGetLastError());
        return 0;
    }
    wl_log("allnet: the Aime server on 127.0.0.1:%d", AIME_PORT);
    for (;;)
    {
        SOCKET c = accept(s, NULL, NULL);
        if (c == INVALID_SOCKET)
            break;
        HANDLE t = CreateThread(NULL, 0, aime_connection, (void *)c, 0, NULL);
        if (t)
            CloseHandle(t);
        else
            closesocket(c);
    }
    return 0;
}

static DWORD WINAPI connection_thread(void *arg)
{
    SOCKET c = (SOCKET)arg;
    wl_busy_enter(); // the server's sockets are not amdaemon's
    enum
    {
        MAX_REQUEST = 1 << 20
    };
    char *buf = (char *)malloc(MAX_REQUEST + 1);
    int len = 0, headerEnd = -1;
    while (buf && headerEnd < 0 && len < MAX_REQUEST)
    {
        int r = recv(c, buf + len, MAX_REQUEST - len, 0);
        if (r <= 0)
            break;
        len += r;
        buf[len] = 0;
        char *e = strstr(buf, "\r\n\r\n");
        if (e)
            headerEnd = (int)(e - buf) + 4;
    }
    if (headerEnd > 0)
    {
        char value[64];
        buf[headerEnd - 2] = 0; // the headers' text, the blank line cut
        int bodyLength = atoi(header_value(buf, "Content-Length", value, sizeof value));
        if (!_stricmp(header_value(buf, "Expect", value, sizeof value), "100-continue"))
            send_all(c, "HTTP/1.1 100 Continue\r\n\r\n", 25);
        if (bodyLength < 0 || bodyLength > MAX_REQUEST - headerEnd)
            bodyLength = MAX_REQUEST - headerEnd;
        while (len < headerEnd + bodyLength)
        {
            int r = recv(c, buf + len, headerEnd + bodyLength - len, 0);
            if (r <= 0)
                break;
            len += r;
        }
        char method[16] = "", path[256] = "";
        sscanf_s(buf, "%15s %255s", method, (unsigned)sizeof method, path, (unsigned)sizeof path);
        const char *headers = strstr(buf, "\r\n") ? strstr(buf, "\r\n") + 2 : "";
        const char *body = buf + headerEnd;
        int n = len - headerEnd;
        int dfi = !_stricmp(header_value(headers, "Pragma", value, sizeof value), "DFI");
        if (strstr(header_value(headers, "Host", value, sizeof value), "amlog"))
        {
            // The play log: logged in full, acknowledged
            static volatile LONG logged;
            if (InterlockedIncrement(&logged) <= 40)
            {
                // amdaemon's ABaaS: the title server's format (16 bytes of header, AES-256-CBC(zlib(JSON))),
                // its key taken from amdaemon's BCryptGenerateSymmetricKey
                static char json[16384];
                int jn = title_decode((const unsigned char *)body, n, json, sizeof json);
                char hex[100];
                int hn = 0;
                for (int i = 0; i < 16 && i < n; i++)
                    hn += snprintf(hex + hn, sizeof hex - hn, "%02x", (unsigned char)body[i]);
                if (jn >= 0)
                    wl_log("allnet: amlog %s %s (%d bytes, header %s): %.*s", method, path, n, hex, jn < 3000 ? jn : 3000, json);
                else
                    wl_log("allnet: amlog %s %s (%d bytes, header %s): not decoded (key %s)", method, path, n, hex,
                           g_aesKeyKnown ? "known" : "not seen");
            }
            // The answer in the same format (am::abaas::HttpResponseDataSuite: the header, the AES, zlib, the
            // JSON's CRC; ResponseJson::analyze reads "upload", "delete", "next_segment"): nothing to send up
            static unsigned char answer[1024];
            // amdaemon's version of the format in the header (02 01; the game's is 01 01)
            int an = n >= 16 ? title_encode_v((const unsigned char *)body, "{\"upload\":[],\"delete\":[]}", answer, sizeof answer,
                                              (unsigned char)body[0], (unsigned char)body[1])
                             : -1;
            if (an > 0)
                respond(c, 200, "Content-Type: application/octet-stream\r\n", (const char *)answer, an);
            else
                respond(c, 200, "Content-Type: text/plain\r\n", "OK", 2);
        }
        else if (!_stricmp(path, "/sys/servlet/PowerOn"))
            allnet_servlet(c, "PowerOn", body, n, dfi);
        else if (!_stricmp(path, "/sys/servlet/DownloadOrder"))
            allnet_servlet(c, "DownloadOrder", body, n, dfi);
        else if (!strncmp(path, "/api/", 5) || strstr(path, "/api/"))
            title_server(c, method, path, headers, body, n);
        else
        {
            wl_log("allnet: %s %s: not known, 404", method, path);
            respond(c, 404, NULL, "", 0);
        }
    }
    free(buf);
    shutdown(c, SD_SEND);
    closesocket(c);
    wl_busy_leave();
    return 0;
}

static DWORD WINAPI server_thread(void *unused)
{
    wl_busy_enter();
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_port = htons((u_short)g_serverPort);
    a.sin_addr.s_addr = wl_link_local();
    if (s == INVALID_SOCKET || bind(s, (const sockaddr *)&a, sizeof a) || listen(s, 16))
    {
        wl_log("allnet: the server could not listen on 127.0.0.1:%d (error %d)", g_serverPort, WSAGetLastError());
        return 0;
    }
    wl_log("allnet: the server on 127.0.0.1:%d", g_serverPort);
    for (;;)
    {
        SOCKET c = accept(s, NULL, NULL);
        if (c == INVALID_SOCKET)
            break;
        HANDLE t = CreateThread(NULL, 0, connection_thread, (void *)c, 0, NULL);
        if (t)
            CloseHandle(t);
        else
            closesocket(c);
    }
    return 0;
}

// SWDC matching (fmp2p): first byte is the type, the rest is XOR 0x73. ConnectTest (0x0c)
// needs no reply. CONNECT (0x15) must be answered with UserIdResult (0x17) or
// CommandInterface::command(MATCHING) fails ([Command+0x3c] stays 0). MATCHING (0x0a)
// is answered with Complete (0x12): UserCount=1, MatchingID=1. The player list waits
// on that callback; without it UpdateTimeoutLeftTime fires (~23s). Each cabinet is matched
// alone: no race between cabinets comes from this server.
#define MATCHING_XOR 0x73
#define MATCHING_TYPE_MATCHING 0x0a
#define MATCHING_TYPE_TEST 0x0c
#define MATCHING_TYPE_COMPLETE 0x12
#define MATCHING_TYPE_CONNECT 0x15
#define MATCHING_TYPE_USERID 0x17
#define MATCHING_USER_ID 1

static int matching_frame_len(unsigned char type)
{
    switch (type)
    {
    case MATCHING_TYPE_TEST:
        return 5;
    case MATCHING_TYPE_CONNECT:
        return 9;
    case MATCHING_TYPE_MATCHING:
        return 37;
    default:
        return 0;
    }
}

static int matching_send(SOCKET c, const unsigned char *p, int n)
{
    int sent = 0;
    while (sent < n)
    {
        int k = send(c, (const char *)p + sent, n - sent, 0);
        if (k <= 0)
            return 0;
        sent += k;
    }
    return 1;
}

static void matching_log_pkt(const char *what, const unsigned char *p, int n)
{
    static volatile LONG logged;
    if (InterlockedIncrement(&logged) > 60)
        return;
    char hex[160];
    int h = n < 40 ? n : 40, pos = 0;
    for (int i = 0; i < h && pos + 3 < (int)sizeof hex; i++)
        pos += snprintf(hex + pos, sizeof hex - pos, "%02x ", p[i]);
    wl_log("allnet: matching %s: %d bytes %s", what, n, hex);
}

static void matching_handle(SOCKET c, unsigned char *pkt, int n)
{
    unsigned char type = pkt[0];
    matching_log_pkt("recv", pkt, n);
    if (type == MATCHING_TYPE_CONNECT)
    {
        unsigned char reply[5];
        unsigned int id = MATCHING_USER_ID;
        reply[0] = MATCHING_TYPE_USERID;
        memcpy(reply + 1, &id, 4);
        for (int i = 1; i < 5; i++)
            reply[i] ^= MATCHING_XOR;
        matching_log_pkt("UserIdResult", reply, 5);
        matching_send(c, reply, 5);
        return;
    }
    if (type == MATCHING_TYPE_MATCHING)
    {
        // Complete: type + xor73(u64 MatchingID, 10×u32 user ids, u8 UserCount) = 50 bytes
        unsigned char reply[50];
        memset(reply, 0, sizeof reply);
        reply[0] = MATCHING_TYPE_COMPLETE;
        unsigned long long mid = MATCHING_USER_ID;
        unsigned int uid = MATCHING_USER_ID;
        memcpy(reply + 1, &mid, 8);
        memcpy(reply + 9, &uid, 4);
        reply[49] = 1;
        for (int i = 1; i < 50; i++)
            reply[i] ^= MATCHING_XOR;
        matching_log_pkt("Complete", reply, 50);
        matching_send(c, reply, 50);
    }
}

static DWORD WINAPI matching_connection(void *arg)
{
    SOCKET c = (SOCKET)arg;
    wl_busy_enter();
    BOOL nodelay = 1;
    setsockopt(c, IPPROTO_TCP, TCP_NODELAY, (const char *)&nodelay, sizeof nodelay);
    unsigned char buf[4096];
    int have = 0;
    for (;;)
    {
        int n = recv(c, (char *)buf + have, (int)sizeof buf - have, 0);
        if (n <= 0)
            break;
        have += n;
        for (;;)
        {
            if (have < 1)
                break;
            int need = matching_frame_len(buf[0]);
            if (need <= 0)
            {
                matching_handle(c, buf, have);
                have = 0;
                break;
            }
            if (have < need)
                break;
            matching_handle(c, buf, need);
            have -= need;
            if (have)
                memmove(buf, buf + need, have);
        }
    }
    shutdown(c, SD_SEND);
    closesocket(c);
    wl_busy_leave();
    return 0;
}

static DWORD WINAPI matching_server(void *unused)
{
    wl_busy_enter();
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_port = htons(MATCHING_PORT);
    a.sin_addr.s_addr = wl_link_local();
    BOOL reuse = 1;
    if (s != INVALID_SOCKET)
        setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&reuse, sizeof reuse);
    if (s == INVALID_SOCKET || bind(s, (const sockaddr *)&a, sizeof a) || listen(s, 16))
    {
        wl_log("allnet: matching could not listen on 127.0.0.1:%d (error %d)", MATCHING_PORT, WSAGetLastError());
        if (s != INVALID_SOCKET)
            closesocket(s);
        wl_busy_leave();
        return 0;
    }
    wl_log("allnet: matching on 127.0.0.1:%d (CONNECT/MATCHING)", MATCHING_PORT);
    for (;;)
    {
        SOCKET c = accept(s, NULL, NULL);
        if (c == INVALID_SOCKET)
            break;
        HANDLE t = CreateThread(NULL, 0, matching_connection, (void *)c, 0, NULL);
        if (t)
            CloseHandle(t);
        else
            closesocket(c);
    }
    return 0;
}

// The game's code is not hooked: with a user id the game takes for a real player
// (SWDC_USER_ID_BASE) and the profile from Artemis, it plays as it is.

// SWDC (and other ALLS titles) treat Alt-Tab as a cabinet fault. Keep telling
// the game its window is in front; windowsloader's own menu still uses the real API.
static HWND(WINAPI *oGetForegroundWindow)(void);
static HWND WINAPI hGetForegroundWindow(void)
{
    HWND w = wl_display_hwnd();
    return w ? w : oGetForegroundWindow();
}

// Artemis (TITLE_SERVER=ARTEMIS) reachable from every process of the game: Initial D Zero's game and
// server box join its UserDB, on the local network
static int artemis_address(unsigned long ip)
{
    return title_artemis() && ip && aime_artemis_ip() == ip;
}

void wl_allnet_allow_artemis(void)
{
    wl_system_allow_check(artemis_address);
}

unsigned long wl_allnet_artemis_ip(void)
{
    return title_artemis() ? aime_artemis_ip() : 0;
}

// In the game: its title server here (LOCAL), or Artemis (TITLE_SERVER=ARTEMIS); connections to :80
void wl_allnet_game(void)
{
    g_serverPort = TITLE_PORT;
    InitializeCriticalSection(&g_inflateLock);
    HMODULE exe = GetModuleHandleW(NULL);
    if (wl_patch_iat(exe, "user32.dll", "GetForegroundWindow", (void *)hGetForegroundWindow, (void **)&oGetForegroundWindow))
        wl_log("allnet: SWDC GetForegroundWindow always the game window");
    if (!wl_patch_iat(exe, "bcrypt.dll", "BCryptGenerateSymmetricKey", (void *)title_BCryptGenerateSymmetricKey, (void **)&oBCryptGenerateSymmetricKey))
        wl_log("allnet: the game's BCryptGenerateSymmetricKey not in its import table: no title key");
    int con = wl_patch_iat(exe, "WS2_32.dll", (const char *)(ULONG_PTR)4, (void *)allnet_connect, (void **)&oconnect) || // by its number
              wl_patch_iat(exe, "WS2_32.dll", "connect", (void *)allnet_connect, (void **)&oconnect);
    int wsaCon = wl_patch_iat(exe, "WS2_32.dll", "WSAConnect", (void *)allnet_WSAConnect, (void **)&oWSAConnect);
    // TITLE_SERVER/TITLE_HOST/TITLE_PORT are read on the first connection (title_from_options)
    wl_log("allnet: the game's connections to the title server to 127.0.0.1:%d: connect %d, WSAConnect %d", TITLE_PORT, con, wsaCon);
    HANDLE t = CreateThread(NULL, 0, server_thread, NULL, 0, NULL);
    if (t)
        CloseHandle(t);
    HANDLE match = CreateThread(NULL, 0, matching_server, NULL, 0, NULL);
    if (match)
        CloseHandle(match);
}

// In the game (Initial D THE ARCADE): the names it looks up itself (its echo and matching servers,
// dac-echo01.sega-initiald.net...) answered as amdaemon's are (address_of: on the server when
// TITLE_SERVER=ARTEMIS)
static int(WSAAPI *oGetAddrInfoW)(PCWSTR, PCWSTR, const ADDRINFOW *, PADDRINFOW *);
static int WSAAPI allnet_GetAddrInfoW(PCWSTR node, PCWSTR service, const ADDRINFOW *hints, PADDRINFOW *result)
{
    char name[256] = "";
    if (node)
        WideCharToMultiByte(CP_ACP, 0, node, -1, name, sizeof name, NULL, NULL);
    const char *a = node ? address_of(name) : NULL;
    log_name("GetAddrInfoW", node ? name : NULL, a);
    if (a == g_absent)
    {
        if (result)
            *result = NULL;
        return WSAHOST_NOT_FOUND;
    }
    if (!a)
        return oGetAddrInfoW(node, service, hints, result);
    wchar_t w[64];
    MultiByteToWideChar(CP_ACP, 0, a, -1, w, 64);
    return oGetAddrInfoW(w, service, hints, result);
}

void wl_allnet_game_names(void)
{
    HMODULE exe = GetModuleHandleW(NULL);
    int gai = wl_patch_iat(exe, "WS2_32.dll", "getaddrinfo", (void *)allnet_getaddrinfo, (void **)&ogetaddrinfo);
    int gaiw = wl_patch_iat(exe, "WS2_32.dll", "GetAddrInfoW", (void *)allnet_GetAddrInfoW, (void **)&oGetAddrInfoW);
    int ghn = wl_patch_iat(exe, "WS2_32.dll", (const char *)(ULONG_PTR)52, (void *)allnet_gethostbyname, (void **)&ogethostbyname) ||
              wl_patch_iat(exe, "WS2_32.dll", "gethostbyname", (void *)allnet_gethostbyname, (void **)&ogethostbyname);
    wl_log("allnet: the game's own name lookups taken: getaddrinfo %d, GetAddrInfoW %d, gethostbyname %d", gai, gaiw, ghn);
}

// In the game (Initial D THE ARCADE): the shop's router its own lookup finds (tenporouter.loc), a
// cabinet's: 10.x.x.254, as its PC checks want it (2.10 and later)
void wl_allnet_game_router(unsigned router)
{
    snprintf(g_router, sizeof g_router, "%u.%u.%u.%u", router >> 24, router >> 16 & 0xFF, router >> 8 & 0xFF, router & 0xFF);
    wl_log("allnet: the game's shop router (tenporouter.loc) at %s", g_router);
}

void wl_allnet_start(unsigned gateway)
{
    snprintf(g_router, sizeof g_router, "%u.%u.%u.%u", gateway >> 24, gateway >> 16 & 0xFF, gateway >> 8 & 0xFF, gateway & 0xFF);
    InitializeCriticalSection(&g_inflateLock);
    HMODULE exe = GetModuleHandleW(NULL);
    int dnsA = wl_patch_iat(exe, "DNSAPI.dll", "DnsQuery_A", (void *)allnet_DnsQuery_A, (void **)&oDnsQuery_A);
    int dnsEx = wl_patch_iat(exe, "DNSAPI.dll", "DnsQueryEx", (void *)allnet_DnsQueryEx, (void **)&oDnsQueryEx);
    int gai = wl_patch_iat(exe, "WS2_32.dll", "getaddrinfo", (void *)allnet_getaddrinfo, (void **)&ogetaddrinfo);
    int con = wl_patch_iat(exe, "WS2_32.dll", (const char *)(ULONG_PTR)4, (void *)allnet_connect, (void **)&oconnect) || // by its number
              wl_patch_iat(exe, "WS2_32.dll", "connect", (void *)allnet_connect, (void **)&oconnect);
    int wsaCon = wl_patch_iat(exe, "WS2_32.dll", "WSAConnect", (void *)allnet_WSAConnect, (void **)&oWSAConnect);
    if (id_game())
    {
        int rf = wl_patch_iat(exe, "WS2_32.dll", (const char *)(ULONG_PTR)17, (void *)allnet_recvfrom, (void **)&orecvfrom) || // by its number
                 wl_patch_iat(exe, "WS2_32.dll", "recvfrom", (void *)allnet_recvfrom, (void **)&orecvfrom);
        wl_log("allnet: the server list's address sent to TITLE_HOST, its answers shown from it (recvfrom %d)", rf);
    }
    // amdaemon's ABaaS key (its amlog requests, decoded in the server's log)
    int key = wl_patch_iat(exe, "bcrypt.dll", "BCryptGenerateSymmetricKey", (void *)title_BCryptGenerateSymmetricKey, (void **)&oBCryptGenerateSymmetricKey);
    wl_log("allnet: amdaemon's imports taken: DnsQuery_A %d, DnsQueryEx %d, getaddrinfo %d, connect %d, WSAConnect %d, BCryptGenerateSymmetricKey %d; the "
           "shop's router at %s",
           dnsA, dnsEx, gai, con, wsaCon, key, g_router);
    // The billing's own libcurl (Initial D 8's alpb) resolves and connects by itself
    HMODULE curl = GetModuleHandleW(L"libcurl.dll");
    if (curl)
    {
        int cgai = wl_patch_iat(curl, "WS2_32.dll", (const char *)(ULONG_PTR)52, (void *)allnet_gethostbyname, (void **)&ogethostbyname) ||
                   wl_patch_iat(curl, "WS2_32.dll", "gethostbyname", (void *)allnet_gethostbyname, (void **)&ogethostbyname);
        int ccon = wl_patch_iat(curl, "WS2_32.dll", (const char *)(ULONG_PTR)4, (void *)allnet_connect, (void **)&oconnect) ||
                   wl_patch_iat(curl, "WS2_32.dll", "connect", (void *)allnet_connect, (void **)&oconnect);
        wl_log("allnet: libcurl's imports taken: names %d, connect %d", cgai, ccon);
    }
    HANDLE t = CreateThread(NULL, 0, server_thread, NULL, 0, NULL);
    if (t)
        CloseHandle(t);
    t = CreateThread(NULL, 0, aime_server, NULL, 0, NULL);
    if (t)
        CloseHandle(t);
}
