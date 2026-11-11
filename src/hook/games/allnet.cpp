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
// - its connections to 192.0.2.1:80 (ALL.Net's HTTP) go to the server below, on 127.0.0.1:40180,
//   those to 192.0.2.1:22345 to the Aime server, on 127.0.0.1:40182, or Artemis :22345
//   when TITLE_SERVER=ARTEMIS;
// - that server answers POST /sys/servlet/PowerOn, ALL.Net's authentication, with the fields
//   ARTEMiS's core/allnet.py gives (its fields, not its code); with "Pragma: DFI" the body is zlib
//   then base64, both ways. The title server it gives the game (uri, a host: the game's library
//   makes "http://" uri ":80" of it, +0x2626f28) is 192.0.2.1 by default, or Artemis when
//   TITLE_SERVER=ARTEMIS (uri/host = TITLE_HOST, default srv.idac.legitech.ovh; the game's
//   connections to that host:80 go to TITLE_PORT, default 80). LOCAL keeps the in-process ABaaS on 127.0.0.1:40181;
// - the title server, in the game's process (below), answers its startup's requests: the
//   season's, events' and settings' data (/api/data/load), empty rankings, the rest acknowledged;
// - the Aime server (below) answers amdaemon as a server that knows no card, unless
//   TITLE_SERVER=ARTEMIS sends lookups to Artemis Aimedb.

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "display.h"
#include "game.h"
#include "hooks.h"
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

static void title_from_options(void)
{
    char server[WL_OPTION_VALUE_SIZE];
    wl_game_option("TITLE_SERVER", server, sizeof server);
    if (_stricmp(server, "ARTEMIS"))
        return;
    char host[WL_OPTION_VALUE_SIZE], portStr[WL_OPTION_VALUE_SIZE];
    wl_game_option("TITLE_HOST", host, sizeof host);
    wl_game_option("TITLE_PORT", portStr, sizeof portStr);
    if (!host[0])
        snprintf(host, sizeof host, "srv.idac.legitech.ovh");
    snprintf(g_titleUri, sizeof g_titleUri, "%s", host);
    g_titleArtemis = 1;
    g_titleHostPort = atoi(portStr);
    if (g_titleHostPort <= 0 || g_titleHostPort > 65535)
        g_titleHostPort = 80;
}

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
    for (int i = 0; name && i < (int)(sizeof local / sizeof local[0]); i++)
        if (!_stricmp(name, local[i]) || !_stricmp(decoded, local[i]))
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

static unsigned long aime_artemis_ip(void)
{
    static unsigned long cached;
    static int tried;
    if (tried)
        return cached;
    tried = 1;
    unsigned long ip = inet_addr(g_titleUri);
    if (ip != INADDR_NONE && ip != INADDR_ANY)
    {
        cached = ip;
        return cached;
    }
    ADDRINFOA hints = {}, *info = NULL;
    hints.ai_family = AF_INET;
    int(WSAAPI *gai)(PCSTR, PCSTR, const ADDRINFOA *, PADDRINFOA *) = ogetaddrinfo ? ogetaddrinfo : getaddrinfo;
    if (gai && !gai(g_titleUri, NULL, &hints, &info) && info)
    {
        cached = ((sockaddr_in *)info->ai_addr)->sin_addr.s_addr;
        freeaddrinfo(info);
    }
    return cached;
}

// ALL.Net's HTTP (192.0.2.1:80 once its name is answered) to the server, Aime's (192.0.2.1:22345) to
// the Aime server or Artemis Aimedb; TITLE_SERVER=ARTEMIS sends the game's title host:80 to TITLE_PORT.
// to is filled then
static int to_server(const sockaddr *a, int len, sockaddr_in *to, const char *how)
{
    const sockaddr_in *in = (const sockaddr_in *)a;
    if (a && len >= (int)sizeof(sockaddr_in) && a->sa_family == AF_INET)
    {
        static volatile LONG logged;
        // Aimedb stays on this PC even when TITLE_SERVER=ARTEMIS. Forwarding
        // hello/campaign to Artemis :22345 made amdaemon close the reader and
        // the attract screen show "Aime under maintenance". /api/user/load still
        // goes to Artemis; lookup below returns this cabinet's aime_user.
        int port = in->sin_addr.s_addr != ALLNET_ADDRESS_N ? 0 : in->sin_port == htons(80) ? g_serverPort : in->sin_port == htons(22345) ? AIME_PORT : 0;
        // Only the title host:80. amlog and other Sega :80 used to be sent to ABaaS too,
        // and amdaemon then wrote SystemError 4102.
        unsigned long titleIp = g_titleArtemis ? aime_artemis_ip() : 0;
        int titleProxy = titleIp && in->sin_port == htons(80) && in->sin_addr.s_addr == titleIp;
        if (InterlockedIncrement(&logged) <= 80)
        {
            const unsigned char *b = (const unsigned char *)&in->sin_addr;
            if (titleProxy)
                wl_log("allnet: %s %u.%u.%u.%u:%u -> 127.0.0.1:%d (Artemis proxy)", how, b[0], b[1], b[2], b[3],
                       ntohs(in->sin_port), TITLE_PORT);
            else
                wl_log("allnet: %s %u.%u.%u.%u:%u%s", how, b[0], b[1], b[2], b[3], ntohs(in->sin_port), port ? " -> this PC's server" : "");
        }
        if (titleProxy)
        {
            *to = *in;
            to->sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            to->sin_port = htons(TITLE_PORT);
            return 1;
        }
        if (port)
        {
            *to = *in;
            to->sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            to->sin_port = htons((u_short)port);
            return 1;
        }
    }
    return 0;
}

static int(WSAAPI *oconnect)(SOCKET, const sockaddr *, int);
static int WSAAPI allnet_connect(SOCKET s, const sockaddr *a, int len)
{
    sockaddr_in to;
    if (to_server(a, len, &to, "connect"))
        return oconnect(s, (const sockaddr *)&to, sizeof to);
    return oconnect(s, a, len);
}

static int(WSAAPI *oWSAConnect)(SOCKET, const sockaddr *, int, LPWSABUF, LPWSABUF, LPQOS, LPQOS);
static int WSAAPI allnet_WSAConnect(SOCKET s, const sockaddr *a, int len, LPWSABUF callerData, LPWSABUF calleeData, LPQOS sqos, LPQOS gqos)
{
    sockaddr_in to;
    if (to_server(a, len, &to, "WSAConnect"))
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
    char serial[32], token[32];
    form_field((char *)form, "serial", serial, sizeof serial);
    form_field((char *)form, "token", token, sizeof token);
    wl_log("allnet: %s: %s", what, (char *)form);
    LeaveCriticalSection(&g_inflateLock);

    char text[1024];
    int tn;
    if (!strcmp(what, "PowerOn"))
    {
        // The PC's own time zone and time
        TIME_ZONE_INFORMATION tz;
        DWORD dst = GetTimeZoneInformation(&tz);
        long bias = -(tz.Bias + (dst == TIME_ZONE_ID_DAYLIGHT ? tz.DaylightBias : 0));
        SYSTEMTIME t;
        GetSystemTime(&t);
        tn = snprintf(text, sizeof text,
                      "stat=1&uri=%s&host=%s&place_id=123&name=windowsloader&nickname=windowsloader&region0=1&region_name0=W&"
                      "region_name1=&region_name2=&region_name3=&country=JPN&allnet_id=456&client_timezone=%c%02ld%02ld&"
                      "utc_time=%04u-%02u-%02uT%02u:%02u:%02uZ&setting=0&res_ver=3&token=%s\n",
                      g_titleUri, g_titleUri, bias < 0 ? '-' : '+', labs(bias) / 60, labs(bias) % 60, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute,
                      t.wSecond, token);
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
        if (n == sizeof g_aesKey && !InterlockedCompareExchange(&g_aesKeyKnown, 1, 0))
            memcpy(g_aesKey, secret, sizeof g_aesKey);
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

static unsigned crc32(const unsigned char *p, int n)
{
    unsigned c = 0xFFFFFFFF;
    while (n-- > 0)
    {
        c ^= *p++;
        for (int k = 0; k < 8; k++)
            c = c >> 1 ^ (0xEDB88320 & (0 - (c & 1)));
    }
    return ~c;
}

// An answer: its header, 01 01, the status (0), the JSON's CRC-32 and its length, big-endian (the
// library checks both, +0x264478a: -8 otherwise), 4 bytes more, then the JSON, if any, packed
static int title_encode(const unsigned char *request, const char *json, unsigned char *out, int room)
{
    unsigned char *head = out;
    int n = json ? (int)strlen(json) : 0;
    unsigned crc = crc32((const unsigned char *)json, n);
    head[0] = 1, head[1] = 1, head[2] = 0, head[3] = 0;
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

// Replace a JSON value after "key": with `value` (already quoted if a string).
static int json_replace_value(char *json, int room, const char *key, const char *value)
{
    char pat[80];
    snprintf(pat, sizeof pat, "\"%s\"", key);
    char *p = strstr(json, pat);
    if (!p)
        return 0;
    p = strchr(p + (int)strlen(pat), ':');
    if (!p)
        return 0;
    for (p++; *p == ' ' || *p == '\t'; p++)
        ;
    char *end = p;
    if (*end == '[' || *end == '{')
    {
        char open = *end, close = (open == '[') ? ']' : '}';
        int depth = 0;
        for (; *end; end++)
        {
            if (*end == open)
                depth++;
            else if (*end == close && --depth == 0)
            {
                end++;
                break;
            }
        }
    }
    else if (*end == '"')
    {
        for (end++; *end && *end != '"'; end++)
            if (*end == '\\' && end[1])
                end++;
        if (*end == '"')
            end++;
    }
    else
        while (*end && *end != ',' && *end != '}' && *end != ' ' && *end != '\n')
            end++;
    int oldn = (int)(end - p), newn = (int)strlen(value), tail = (int)strlen(end);
    if ((int)strlen(json) - oldn + newn + 1 > room)
        return 0;
    memmove(p + newn, end, (size_t)tail + 1);
    memcpy(p, value, (size_t)newn);
    return 1;
}

static int json_object_has_fields(const char *json, const char *key)
{
    if (!json || !key)
        return 0;
    char pat[64];
    snprintf(pat, sizeof pat, "\"%s\"", key);
    const char *p = strstr(json, pat);
    if (!p)
        return 0;
    p = strchr(p, '{');
    if (!p)
        return 0;
    for (p++; *p; p++)
        if (*p != ' ' && *p != '\n' && *p != '\r' && *p != '\t')
            return *p != '}';
    return 0;
}

static void swdc_user_path(int user_id, char *out, size_t size)
{
    char dir[MAX_PATH] = "";
    HMODULE dll = GetModuleHandleA("windowsloader64.dll");
    if (!dll)
        dll = GetModuleHandleA("windowsloader.dll");
    if (dll)
        GetModuleFileNameA(dll, dir, MAX_PATH);
    char *slash = strrchr(dir, '\\');
    if (slash)
        slash[1] = 0;
    else
        snprintf(dir, sizeof dir, ".\\");
    snprintf(out, size, "%sswdc-user-%d.json", dir, user_id);
}

static void swdc_user_store(int user_id, const char *json, int n)
{
    if (user_id <= 0 || !json || n <= 0)
        return;
    char path[MAX_PATH];
    swdc_user_path(user_id, path, sizeof path);
    HANDLE f = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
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

static int g_swdcUserId;
static char g_swdcName[64];
static wchar_t g_swdcNameWide[32];
static int g_swdcNameWideNum; // FString Num, includes the trailing NUL
static int g_swdcEntrant = 87;
static int g_swdcHasProfile; // 1 only after Artemis (or NewcomerRegister) has a real name
static char *g_swdcPlayer;

// NewYear convert / empty season-keep can wipe EntrantID to 0. Restore the
// team the card already signed, nothing else (no guest flag, no fake level).
static void swdc_keep_driver(char *player, const char *why)
{
    if (!player || !g_swdcHasProfile)
        return;
    g_swdcPlayer = player;
    if (g_swdcEntrant > 0)
    {
        if (*(int *)(player + 0x3F0) <= 0)
            *(int *)(player + 0x3F0) = g_swdcEntrant;
        if (*(int *)(player + 0x400) <= 0)
            *(int *)(player + 0x400) = g_swdcEntrant;
    }
    if (why)
        wl_log("allnet: SWDC keep driver (%s) team+0x3F0=%d +0x400=%d",
               why,
               *(int *)(player + 0x3F0),
               *(int *)(player + 0x400));
}
static int title_forward(const char *method, const char *path, const char *body, int n, unsigned char *out, int room);

static void swdc_set_name(const char *utf8, int n)
{
    if (!utf8 || n <= 0)
        return;
    if (n > (int)sizeof g_swdcName - 1)
        n = (int)sizeof g_swdcName - 1;
    memcpy(g_swdcName, utf8, (size_t)n);
    g_swdcName[n] = 0;
    int w = MultiByteToWideChar(CP_UTF8, 0, utf8, n, g_swdcNameWide, (int)(sizeof g_swdcNameWide / sizeof g_swdcNameWide[0]) - 1);
    if (w <= 0)
        w = MultiByteToWideChar(CP_ACP, 0, utf8, n, g_swdcNameWide, (int)(sizeof g_swdcNameWide / sizeof g_swdcNameWide[0]) - 1);
    if (w < 0)
        w = 0;
    g_swdcNameWide[w] = 0;
    g_swdcNameWideNum = w + 1;
}

static void swdc_take_name_from_json(const char *json)
{
    static const char *keys[] = {"\"UserName\"", "\"name\""};
    for (int k = 0; k < 2; k++)
    {
        const char *p = strstr(json, keys[k]);
        if (!p)
            continue;
        p = strchr(p + (int)strlen(keys[k]), ':');
        if (!p)
            continue;
        for (p++; *p == ' ' || *p == '\t'; p++)
            ;
        if (*p != '"')
            continue;
        p++;
        const char *end = p;
        while (*end && *end != '"')
        {
            if (*end == '\\' && end[1])
                end += 2;
            else
                end++;
        }
        if (end > p)
        {
            swdc_set_name(p, (int)(end - p));
            wl_log("allnet: SWDC name from JSON '%s' wideNum=%d", g_swdcName, g_swdcNameWideNum);
            return;
        }
    }
}

static void swdc_unix_number(char *out, int room)
{
    snprintf(out, room, "%llu", (unsigned long long)time(NULL));
}


void wl_swdc_on_debug(const char *text)
{
    if (!text)
        return;
    const char *p;
    if ((p = strstr(text, "SetPlayerUserName (Name:")) != NULL)
    {
        p += 24;
        int i = 0;
        while (i < (int)sizeof g_swdcName - 1 && p[i] && p[i] != ')')
            g_swdcName[i] = p[i], i++;
        g_swdcName[i] = 0;
        swdc_set_name(g_swdcName, i);
        g_swdcHasProfile = 1;
        wl_log("allnet: SWDC registered name '%s'", g_swdcName);
    }
    if ((p = strstr(text, "SetPlayerEntrant (Entrant:")) != NULL)
        g_swdcEntrant = atoi(p + 26);
    // GameOver DataSaveStart can POST the live USTRUCT once client conversion
    // is on. A stub here would overwrite t087_parameter_guage / bitlists.
    // The game saves the new player itself (SavePostEntranceData, with its name): no profile of
    // this DLL's is pushed to the server any more.
}

static int swdc_user_load(int user_id, char *json, int room)
{
    if (user_id <= 0)
        return -1;
    char path[MAX_PATH];
    swdc_user_path(user_id, path, sizeof path);
    HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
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
    static volatile LONG once;
    if (!InterlockedExchange(&once, 1))
        InitializeCriticalSection(&lock);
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
    if (g_titleArtemis)
    {
        on = title_forward(method, path, body, n, out, sizeof out);
        if (on >= 0)
            wl_log("allnet: Artemis proxy %s -> %d bytes", path, on);
        if (on >= 16 && path && strstr(path, "/api/user/load") && user_id > 0)
        {
            static char got[1 << 18];
            int gn = title_decode(out, on, got, sizeof got);
            int empty = gn < 0 || (!strstr(got, "\"name\"") && !json_object_has_fields(got, "savedata"));
            g_swdcUserId = user_id;
            if (empty)
            {
                g_swdcHasProfile = 0;
                g_swdcName[0] = 0;
                g_swdcNameWideNum = 0;
                wl_log("allnet: user/load user_id=%d empty savedata (newcomer)", user_id);
            }
            else if (gn > 0)
            {
                swdc_take_name_from_json(got);
                g_swdcHasProfile = g_swdcName[0] ? 1 : 0;
                if (!g_swdcHasProfile)
                    wl_log("allnet: user/load user_id=%d savedata without name (newcomer)", user_id);
            }
            // The answer goes to the game as Artemis wrote it. This proxy used to rewrite every profile
            // here (login_count 1, driver_level 2, penalties 0, dates now, menus, team): each login
            // was then a first one (the same present) and the level a race gained was lost again.
        }
    }
    if (on < 0)
    {
        static char answer[1 << 16];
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
// by the next one (64 hello: 65), status 1; no card is known: a lookup gives user -1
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
// there: hello and campaigns stay on this PC (forwarded, amdaemon closed the reader, "Aime under
// maintenance"), and each goes on a connection of its own.
static int aime_artemis_user(const unsigned char *q, int length)
{
    unsigned long ip = g_titleArtemis ? aime_artemis_ip() : 0;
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
            memcpy(&uid, a + 0x20, 4);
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
    case 0x66: // goodbye
        return 0;
    default: // 07 and 09 logs, 13 the extended one, 64 hello: the header only
        break;
    }
    memset(a, 0, length);
    a[0] = 0x3E, a[1] = 0xA1;
    a[2] = q[2], a[3] = q[3]; // the protocol's version, the request's
    a[4] = (unsigned char)code, a[5] = (unsigned char)(code >> 8);
    a[6] = (unsigned char)length, a[7] = (unsigned char)(length >> 8);
    a[8] = 1;                       // status: done
    memcpy(a + 10, q + 10, 6 + 4 + 12); // the game, the shop, the keychip
    if (cmd == 0x04 || cmd == 0x05 || cmd == 0x0F || cmd == 0x11)
    {
        // The card's aime_user is Artemis's (TITLE_SERVER=ARTEMIS); without Artemis, user 7 for every
        // card, as before. A card Artemis does not know: -1, and amdaemon then registers it (05).
        int length = q[6] | q[7] << 8;
        int uid = aime_artemis_user(q, length);
        int asked = uid != -2;
        if (!asked)
            uid = g_titleArtemis ? -1 : 7;
        int game = !memcmp(q + 10, "SDDS", 4) && uid > 0;
        if (game)
            uid += SWDC_USER_ID_BASE;
        memcpy(a + 0x20, &uid, 4);
        wl_log("allnet: aime: %s cmd %02x -> user_id %d%s", cmd == 0x05 ? "register" : "lookup", cmd, uid,
               !asked ? (g_titleArtemis ? " (Artemis Aimedb did not answer)" : "") : game ? " (Artemis's + SWDC base)" : " (Artemis)");
    }
    if (cmd == 0x11)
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
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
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
        if (!_stricmp(path, "/sys/servlet/PowerOn"))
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
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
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
// on that callback; without it UpdateTimeoutLeftTime fires (~23s). Full P2P race later.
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
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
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

// ImportBits Atoi's each TCHAR ('0'/'1' unlocked, '2' locked) and writes
// element[i].status at dest+8 + i*16. GetStatus (0x2eef20) uses the mode as
// index; if index >= Num it returns dest+0x18 (status at dest+0x20) — that's
// why Settings/Story/National stay locked when the array is short. 0x32d2d0
// refuses to lower a status (logs "return from 2 to 0" and keeps 2), so the
// JSON string at LoginPreview+0x60 never unlocks via list2. Direct writes
// match ImportBits itself.
// ImportBits: '0'/'1' unlocked, '2' locked. The Top Menu widget
// (0x2efd30) only treats status == 1 as selectable. '0' stays grey.
// Unlocker writes 1 for TeamSelect/Qualifying; Settings/Story/National
// need the same value.
static const char g_swdcTopmenuAscii[] = "111211111";
static wchar_t g_swdcTopmenuBits[] = L"111211111";
static int swdc_ptr_ok(const void *p)
{
    UINT_PTR a = (UINT_PTR)p;
    return a > 0x10000 && a < (UINT_PTR)0x00007FFFFFFFFFFFULL;
}
static void swdc_log_bits(const char *what, void *src)
{
    int num = src ? *(int *)((char *)src + 8) : 0;
    wchar_t *chars = src ? *(wchar_t **)src : NULL;
    static LONG logged;
    if (InterlockedIncrement(&logged) > 12)
        return;
    if (num <= 1 || !chars)
        wl_log("allnet: SWDC %s InBitsString empty (Num=%d)", what, num);
    else
        wl_log("allnet: SWDC %s InBitsString Num=%d first='%c'(%d)",
               what, num, chars[0] >= 32 && chars[0] < 127 ? (char)chars[0] : '?', (int)chars[0]);
}

typedef void (*SwdcImportBits)(void *dest, void *src);
static SwdcImportBits oImportBits1, oImportBits2, oImportBits3;
static void hImportBits1(void *dest, void *src)
{
    swdc_log_bits("topmenu", src);
    int num = src ? *(int *)((char *)src + 8) : 0;
    char fake[16];
    if (g_swdcHasProfile && num <= 1)
    {
        memset(fake, 0, sizeof fake);
        *(wchar_t **)fake = g_swdcTopmenuBits;
        *(int *)(fake + 8) = 10;
        *(int *)(fake + 12) = 10;
        wl_log("allnet: SWDC topmenu InBitsString filled (ParseJson left Num=%d)", num);
        src = fake;
    }
    oImportBits1(dest, src);
}
static void hImportBits2(void *dest, void *src)
{
    swdc_log_bits("icons", src);
    oImportBits2(dest, src);
}
static void hImportBits3(void *dest, void *src)
{
    swdc_log_bits("list2", src);
    oImportBits3(dest, src);
}

static long long swdc_unix_now(void)
{
    return (long long)time(NULL);
}

static unsigned long long swdc_unix_ticks(long long unix_now)
{
    return 621355968000000000ULL + (unsigned long long)unix_now * 10000000ULL;
}

// LoginPreview convert 0x322180 reads unix at src+0x3580 (3 TArray + int64
// after +0x3550) and writes FDateTime ticks to player+0xfb8. That is the
// COMPETITION LICENSE DATE. 0x322860 (below) only runs after Yes.
static void swdc_fix_login_src(void *src, const char *where)
{
    if (!src)
        return;
    if (!g_swdcHasProfile)
        return;
    long long unix_now = swdc_unix_now();
    long long *play_date = (long long *)((char *)src + 0x3580);
    long long was = *play_date;
    if (was <= 0 || was > 4000000000LL)
    {
        *play_date = unix_now;
        wl_log("allnet: SWDC %s unix=%lld (was %lld) at +0x3580", where, unix_now, was);
    }
    else
        wl_log("allnet: SWDC %s date already unix=%lld", where, was);
    if (g_swdcEntrant > 0)
    {
        static const int offs[] = {0x35A8, 0x35AC, 0x35B0, 0x35B4};
        for (int i = 0; i < 4; i++)
        {
            int *slot = (int *)((char *)src + offs[i]);
            if (*slot <= 0)
                *slot = g_swdcEntrant;
        }
    }
}


typedef void (*SwdcLoginDate)(void *self, void *src);
static SwdcLoginDate oLoginDate;
static void hLoginDate(void *self, void *src)
{
    swdc_fix_login_src(src, "login-date");
    oLoginDate(self, src);
}

// UNetPlayer::UpdateFromDownloadLoginPreviewData — this is what fills the
// COMPETITION LICENSE. unix first_play_date is at src+0x28, last at +0x40;
// FDateTime ticks land at player+0x2d8. 0x322860 only runs after Yes.
typedef void (*SwdcLoginPreview)(void *self, void *src);
static SwdcLoginPreview oLoginPreview;
static void hLoginPreview(void *self, void *src)
{
    long long unix_now = swdc_unix_now();
    if (src)
    {
        long long *first = (long long *)((char *)src + 0x28);
        long long *last = (long long *)((char *)src + 0x40);
        int team_4c = *(int *)((char *)src + 0x4C);
        int team_b8 = *(int *)((char *)src + 0xB8);
        wl_log("allnet: SWDC LoginPreview unix +0x28=%lld +0x40=%lld team +0x4c=%d +0xb8=%d hasProfile=%d "
               "FStrNum +0x60=%d +0x70=%d +0x98=%d +0xA8=%d",
               *first, *last, team_4c, team_b8, g_swdcHasProfile,
               *(int *)((char *)src + 0x68), *(int *)((char *)src + 0x78),
               *(int *)((char *)src + 0xA0), *(int *)((char *)src + 0xB0));
        // Always Normal. Empty newcomer convert otherwise trips "About Your Play Data".
        *((unsigned char *)src + 0x10) = 0;
        *((unsigned char *)src + 0x11) = 0;
        if (g_swdcHasProfile)
        {
            if (*first <= 0 || *first > 4000000000LL)
                *first = unix_now;
            if (*last <= 0 || *last > 4000000000LL)
                *last = unix_now;
            if (g_swdcEntrant > 0)
            {
                int offs[] = {0x4C, 0x54, 0xB8};
                for (int i = 0; i < 3; i++)
                {
                    int *slot = (int *)((char *)src + offs[i]);
                    if (*slot <= 0)
                        *slot = g_swdcEntrant;
                }
            }
        }
    }
    else
        wl_log("allnet: SWDC LoginPreview src=null");
    oLoginPreview(self, src);
    if (self)
    {
        char *download = *(char **)((char *)self + 0x50);
        char *player = *(char **)((char *)self + 0x40);
        if (download)
            download[0x338] = 16;
        if (player)
        {
            player[0x348] = 0;
            player[0xFA8] = 0;
            *(int *)(player + 0xF98) = 0;
        }
    }
}

typedef void (*SwdcLoginTeam)(void *self, void *src);
static SwdcLoginTeam oLoginTeam;
static void hLoginTeam(void *self, void *src)
{
    swdc_fix_login_src(src, "login-team");
    oLoginTeam(self, src);
}

// StartPlayData convert (after Yes). Preview download lives at src+0xf88.
// UserName is the FString at +0x38; first_play_date int64 at +0x80.
// The function starts 40 55 (REX + push rbp), not a bare 55.
typedef void (*SwdcConvertPreview)(void *self, void *src);
static SwdcConvertPreview oConvertPreview;
static void hConvertPreview(void *self, void *src)
{
    long long unix_now = swdc_unix_now();
    if (src)
    {
        char *preview = (char *)src + 0xf88;
        long long *play_date = (long long *)(preview + 0x80);
        long long was = *play_date;
        if (g_swdcHasProfile && (was <= 0 || was > 4000000000LL))
        {
            *play_date = unix_now;
            wl_log("allnet: SWDC injected first_play_date unix=%lld (was %lld)", unix_now, was);
        }
        else
            wl_log("allnet: SWDC preview convert date unix=%lld hasProfile=%d", was, g_swdcHasProfile);
        // The UserName is the server's ("name", Artemis's swdc module). It is no longer put in here
        // from this DLL's buffer: the game reallocated that FString at the next login and
        // FMallocBinned2 stopped it ("Attempt to realloc an unrecognized block").
        // StartPlayData overwrites the live player after Yes. Empty team/level
        // left Entrant=0 (invisible car) and Driverlevel:1 (menus locked).
        int *level = (int *)(preview + 0xA8);
        int *level2 = (int *)(preview + 0x20);
        int *team = (int *)(preview + 0x278);
        wl_log("allnet: SWDC StartPlayData level=%d team+0x278=%d guest+0x28=%d hasProfile=%d",
               *level, *team, (int)(unsigned char)preview[0x28], g_swdcHasProfile);
        if (g_swdcHasProfile)
        {
            if (g_swdcEntrant > 0 && *team <= 0)
                *team = g_swdcEntrant;
            preview[0x28] = 0;
        }
        preview[0x24] = 0;
        preview[0x25] = 0;
        preview[0x2C4] = 0;
        *(int *)(preview + 0x2C0) = 0;
    }
    else
        wl_log("allnet: SWDC preview convert src=null");
    oConvertPreview(self, src);
    if (self)
    {
        char *download = *(char **)((char *)self + 0x50);
        if (download)
            download[0x338] = 16;
    }
    if (self && g_swdcHasProfile)
    {
        char *player = *(char **)((char *)self + 0x40);
        if (player)
        {
            *(unsigned long long *)(player + 0x2d8) = swdc_unix_ticks(unix_now);
            player[0x348] = 0;
            player[0xFA8] = 0;
            *(int *)(player + 0xF98) = 0;
            swdc_keep_driver(player, "after convert");
        }
    }
}

// 0x14039a420: ErrorBadVersion when saved play version > this ROM's table[16].
typedef void *(*SwdcGetLoginResp)(void *self, void *out);
static SwdcGetLoginResp oGetLoginResp;
static void *hGetLoginResp(void *self, void *out)
{
    int saved = 0;
    void *p = NULL;
    if (self)
        p = *(void **)((char *)self + 0x80);
    if (p)
        saved = *(int *)((char *)p + 8);
    int current = -1;
    HMODULE exe = GetModuleHandleW(NULL);
    if (exe)
    {
        char tmp[24];
        memset(tmp, 0, sizeof tmp);
        typedef void *(*GetVer)(void *, void *);
        GetVer getver = (GetVer)((BYTE *)exe + 0x3181B0);
        void *cur = getver((char *)exe + 0x4A66150, tmp);
        if (cur)
            current = *(int *)((char *)cur + 8);
    }
    if (g_swdcHasProfile && p && saved >= 0 && saved <= 64 && current >= 0 && saved > current)
    {
        *(int *)((char *)p + 8) = current;
        wl_log("allnet: GetLoginResponse clamp saved %d -> current %d", saved, current);
        saved = current;
    }
    void *r = oGetLoginResp(self, out);
    unsigned kind = out ? (unsigned)((unsigned char *)out)[8] : 255;
    wl_log("allnet: GetLoginResponse kind=%u saved=%d current=%d p=%p", kind, saved, current, p);
    return r;
}

// 0x14032e010: skip convert when download+0x28 == 1 (empty/newcomer path).
// Login then shows the raw preview (UserName ok, dates stay 0 → DATE 1/1/1).
typedef unsigned char (*SwdcSkipConvert)(void *self);
static SwdcSkipConvert oSkipConvert;
static unsigned char hSkipConvert(void *self)
{
    unsigned char skip = oSkipConvert(self);
    if (g_swdcHasProfile && g_swdcNameWideNum > 1)
    {
        char *download = *(char **)((char *)self + 0x50);
        if (download)
            download[0x28] = 0;
        if (skip)
            wl_log("allnet: SWDC skipped preview convert, forcing it (cleared newcomer flag)");
        return 0;
    }
    return skip;
}

// IDAC's LoginCheckLock returns new_player=0 when a profile exists. SWDC has no
// such field: ANewcomerRegisterSequence::BeginPlay is the equivalent signal.
typedef void (*SwdcNewcomerBegin)(void *self);
static SwdcNewcomerBegin oNewcomerBegin;
static void hNewcomerBegin(void *self)
{
    wl_log("allnet: SWDC NewcomerRegister BeginPlay (name='%s' wideNum=%d user=%d)",
           g_swdcName, g_swdcNameWideNum, g_swdcUserId);
    oNewcomerBegin(self);
}

// ANewYearSequence::ExecutePlayerDataConvertIfNeeded. With client conversion
// on, it maps team 87 → row 89 (missing) and ResetConvertResultData wipes
// EntrantID to 0 (invisible car) and drops driver level.
typedef void (*SwdcNewYearCvt)(void *self);
static SwdcNewYearCvt oNewYearCvt;
static void hNewYearCvt(void *self)
{
    (void)self;
    wl_log("allnet: SWDC skip NewYear series convert (keeps team %d / level)", g_swdcEntrant);
    if (g_swdcPlayer)
        swdc_keep_driver(g_swdcPlayer, "NewYear convert skip");
}

// Relogin runs UpdateSignKeepingFromSeasonResult with empty season results,
// so the live matching/race Entrant stays 0 (invisible car, frozen AI, no
// laps) even though license team +0x400 is 87. Re-sign like NewcomerRegister.
typedef void (*SwdcSignNewcomer)(void *self, void *entrant);
static SwdcSignNewcomer pSignNewcomer;
static void *g_swdcNamedValueType;
typedef void (*SwdcUpdateSign)(void *self);
static SwdcUpdateSign oUpdateSign;
static void hUpdateSign(void *self)
{
    oUpdateSign(self);
    if (!g_swdcHasProfile || g_swdcEntrant <= 0 || !pSignNewcomer || !g_swdcNamedValueType)
        return;
    struct
    {
        void *type;
        int id;
        int pad;
    } dummy;
    dummy.type = g_swdcNamedValueType;
    dummy.id = g_swdcEntrant;
    dummy.pad = 0;
    pSignNewcomer(self, &dummy);
    wl_log("allnet: SWDC SignForNewcomerWith(%d) after season-result keep", g_swdcEntrant);
    if (g_swdcPlayer)
        swdc_keep_driver(g_swdcPlayer, "after season sign");
}

// NewYear EndPlay always calls this even when convert was skipped, and the
// empty convert buffer overwrites the live player (Driverlevel 1, Entrant 0).
typedef void (*SwdcResetCvt)(void *self);
static SwdcResetCvt oResetCvt;
static void hResetCvt(void *self)
{
    (void)self;
    wl_log("allnet: SWDC skip ResetConvertResultData (keeps team %d / level)", g_swdcEntrant);
    if (g_swdcPlayer)
        swdc_keep_driver(g_swdcPlayer, "skipped reset");
}

// ANewYearSequence::BeginPlay always plays the 2018/2019 season cinematic.
// Call EndPlay as soon as BeginPlay returns so login skips straight ahead.
typedef void (*SwdcNewYearBegin)(void *self);
static SwdcNewYearBegin oNewYearBegin;
typedef void (*SwdcNewYearEnd)(void *self, unsigned char);
static SwdcNewYearEnd pNewYearEnd;
static void hNewYearBegin(void *self)
{
    wl_log("allnet: SWDC skip NewYear cinematic");
    oNewYearBegin(self);
    if (pNewYearEnd)
        pNewYearEnd(self, 0);
}

typedef void (*SwdcUnlocker)(void *self);
static SwdcUnlocker oUnlocker;
static void hUnlocker(void *self)
{
    // The game's own locks (by driver level): the menus are no longer all forced open here.
    oUnlocker(self);
}

typedef void (*SwdcDataSaveStart)(void *self);
static SwdcDataSaveStart oDataSaveStart;
static void hDataSaveStart(void *self)
{
    unsigned done = 99;
    float timeout = 0.f;
    if (self && swdc_ptr_ok(self))
    {
        done = ((unsigned char *)self)[0x3c0];
        timeout = *(float *)((char *)self + 0x3c4);
    }
    wl_log("allnet: SWDC DataSaveStart self=%p done=%u timeout=%.2f player=%p",
           self, done, timeout, g_swdcPlayer);
    oDataSaveStart(self);
    if (self && swdc_ptr_ok(self))
        wl_log("allnet: SWDC DataSaveStart after done=%u", (unsigned)((unsigned char *)self)[0x3c0]);
}

// ABaaS pump: empty delegate at inner+0x150 → return without HTTP.
typedef void (*SwdcAbaasStart)(void *wrap, int mode);
static SwdcAbaasStart oAbaasStart;
static void hAbaasStart(void *wrap, int mode)
{
    char *inner = (wrap && swdc_ptr_ok(wrap)) ? *(char **)((char *)wrap + 0x10) : NULL;
    int busy = -1, type = -1, pump = -1, bodyNum = -1;
    if (inner && swdc_ptr_ok(inner))
    {
        busy = (unsigned char)inner[0x3c];
        type = *(int *)(inner + 0x37b0);
        pump = *(int *)(inner + 0x180);
        char *req = *(char **)(inner + 0x1a0);
        if (req && swdc_ptr_ok(req))
            bodyNum = *(int *)(req + 0x1a0);
    }
    wl_log("allnet: SWDC ABaaS start mode=%d wrap=%p inner=%p busy=%d type=%d pumpNum=%d bodyNum=%d",
           mode, wrap, inner, busy, type, pump, bodyNum);
    oAbaasStart(wrap, mode);
}

static void swdc_hook_importers(HMODULE exe)
{
    BYTE *base = (BYTE *)exe;
    static const unsigned char expectBits[] = {0x4C, 0x8B, 0xDC}; // mov r11, rsp
    struct
    {
        unsigned rva;
        void *detour;
        void **original;
        const unsigned char *expect;
        int expectn;
        const char *what;
    } items[] = {
        {0x311d60, (void *)hImportBits1, (void **)&oImportBits1, expectBits, 3, "SWDC ImportBits (topmenu)"},
        {0x311f30, (void *)hImportBits2, (void **)&oImportBits2, expectBits, 3, "SWDC ImportBits (icons)"},
        {0x3122d0, (void *)hImportBits3, (void **)&oImportBits3, expectBits, 3, "SWDC ImportBits (list2)"},
        {0x32e010, (void *)hSkipConvert, (void **)&oSkipConvert, (const unsigned char *)"\x48\x8B\x41\x50", 4, "SWDC skip preview convert"},
        {0x3259e0, (void *)hLoginPreview, (void **)&oLoginPreview, (const unsigned char *)"\x40\x55", 2, "SWDC LoginPreview convert"},
        {0x39a420, (void *)hGetLoginResp, (void **)&oGetLoginResp, (const unsigned char *)"\x48\x89\x5C\x24\x08", 5, "SWDC GetLoginResponse"},
        {0x322180, (void *)hLoginDate, (void **)&oLoginDate, (const unsigned char *)"\x40\x55", 2, "SWDC login license date"},
        {0x322280, (void *)hLoginTeam, (void **)&oLoginTeam, (const unsigned char *)"\x48\x89\x5C\x24\x10", 5, "SWDC login team convert"},
        {0x322860, (void *)hConvertPreview, (void **)&oConvertPreview, (const unsigned char *)"\x40\x55", 2, "SWDC preview convert (UserName)"},
        {0x44a030, (void *)hNewcomerBegin, (void **)&oNewcomerBegin, (const unsigned char *)"\x48\x89\x5C\x24\x10", 5, "SWDC NewcomerRegister BeginPlay"},
        {0x39c2e0, (void *)hNewYearCvt, (void **)&oNewYearCvt, (const unsigned char *)"\x40\x53\x48\x83\xEC\x30", 6, "SWDC NewYear series convert"},
        {0x342890, (void *)hResetCvt, (void **)&oResetCvt, (const unsigned char *)"\x40\x53\x48\x83\xEC\x30", 6, "SWDC ResetConvertResultData"},
        {0x44a590, (void *)hNewYearBegin, (void **)&oNewYearBegin, (const unsigned char *)"\x4C\x8B\xDC\x57\x48\x81", 6, "SWDC NewYear BeginPlay"},
        {0x36eba0, (void *)hUpdateSign, (void **)&oUpdateSign, (const unsigned char *)"\x48\x89\x5C\x24\x08", 5, "SWDC season sign keep"},
        {0x37ca80, (void *)hUnlocker, (void **)&oUnlocker, (const unsigned char *)"\x40\x53\x48\x83\xEC\x40", 6, "SWDC TopMenu Unlocker"},
        {0x447000, (void *)hDataSaveStart, (void **)&oDataSaveStart, (const unsigned char *)"\x40\x53\x48\x83\xEC\x30", 6, "SWDC GameOver DataSaveStart"},
        {0x3ee570, (void *)hAbaasStart, (void **)&oAbaasStart, (const unsigned char *)"\x40\x53\x48\x83\xEC\x20", 6, "SWDC ABaaS start"},
    };
    for (int i = 0; i < (int)(sizeof items / sizeof items[0]); i++)
    {
        BYTE *at = base + items[i].rva;
        if (memcmp(at, items[i].expect, (size_t)items[i].expectn))
        {
            wl_log("allnet: %s at %p: bytes differ (another build?)", items[i].what, at);
            continue;
        }
        wl_hook_code(at, items[i].detour, items[i].original, items[i].what);
    }
    pNewYearEnd = (SwdcNewYearEnd)(base + 0x44a680);
    pSignNewcomer = (SwdcSignNewcomer)(base + 0x36e3c0);
    g_swdcNamedValueType = base + 0x2F138E8;
}

// SWDC (and other ALLS titles) treat Alt-Tab as a cabinet fault. Keep telling
// the game its window is in front; windowsloader's own menu still uses the real API.
static HWND(WINAPI *oGetForegroundWindow)(void);
static HWND WINAPI hGetForegroundWindow(void)
{
    HWND w = wl_display_hwnd();
    return w ? w : oGetForegroundWindow();
}

// In the game: its title server here (LOCAL), or Artemis (TITLE_SERVER=ARTEMIS); connections to :80
void wl_allnet_game(void)
{
    title_from_options();
    g_serverPort = TITLE_PORT;
    InitializeCriticalSection(&g_inflateLock);
    HMODULE exe = GetModuleHandleW(NULL);
    swdc_hook_importers(exe);
    if (wl_patch_iat(exe, "user32.dll", "GetForegroundWindow", (void *)hGetForegroundWindow, (void **)&oGetForegroundWindow))
        wl_log("allnet: SWDC GetForegroundWindow always the game window");
    if (!wl_patch_iat(exe, "bcrypt.dll", "BCryptGenerateSymmetricKey", (void *)title_BCryptGenerateSymmetricKey, (void **)&oBCryptGenerateSymmetricKey))
        wl_log("allnet: the game's BCryptGenerateSymmetricKey not in its import table: no title key");
    int con = wl_patch_iat(exe, "WS2_32.dll", (const char *)(ULONG_PTR)4, (void *)allnet_connect, (void **)&oconnect) || // by its number
              wl_patch_iat(exe, "WS2_32.dll", "connect", (void *)allnet_connect, (void **)&oconnect);
    int wsaCon = wl_patch_iat(exe, "WS2_32.dll", "WSAConnect", (void *)allnet_WSAConnect, (void **)&oWSAConnect);
    if (g_titleArtemis)
        wl_log("allnet: the game's title server is Artemis (%s:%d via 127.0.0.1:%d): connect %d, WSAConnect %d", g_titleUri, g_titleHostPort, TITLE_PORT,
               con, wsaCon);
    else
        wl_log("allnet: the game's connections to the title server (%s:80) to 127.0.0.1:%d: connect %d, WSAConnect %d", ALLNET_ADDRESS, TITLE_PORT, con,
               wsaCon);
    HANDLE t = CreateThread(NULL, 0, server_thread, NULL, 0, NULL);
    if (t)
        CloseHandle(t);
    HANDLE match = CreateThread(NULL, 0, matching_server, NULL, 0, NULL);
    if (match)
        CloseHandle(match);
}

void wl_allnet_start(unsigned gateway)
{
    title_from_options();
    snprintf(g_router, sizeof g_router, "%u.%u.%u.%u", gateway >> 24, gateway >> 16 & 0xFF, gateway >> 8 & 0xFF, gateway & 0xFF);
    InitializeCriticalSection(&g_inflateLock);
    HMODULE exe = GetModuleHandleW(NULL);
    int dnsA = wl_patch_iat(exe, "DNSAPI.dll", "DnsQuery_A", (void *)allnet_DnsQuery_A, (void **)&oDnsQuery_A);
    int dnsEx = wl_patch_iat(exe, "DNSAPI.dll", "DnsQueryEx", (void *)allnet_DnsQueryEx, (void **)&oDnsQueryEx);
    int gai = wl_patch_iat(exe, "WS2_32.dll", "getaddrinfo", (void *)allnet_getaddrinfo, (void **)&ogetaddrinfo);
    int con = wl_patch_iat(exe, "WS2_32.dll", (const char *)(ULONG_PTR)4, (void *)allnet_connect, (void **)&oconnect) || // by its number
              wl_patch_iat(exe, "WS2_32.dll", "connect", (void *)allnet_connect, (void **)&oconnect);
    int wsaCon = wl_patch_iat(exe, "WS2_32.dll", "WSAConnect", (void *)allnet_WSAConnect, (void **)&oWSAConnect);
    wl_log("allnet: amdaemon's imports taken: DnsQuery_A %d, DnsQueryEx %d, getaddrinfo %d, connect %d, WSAConnect %d; the shop's router at %s", dnsA,
           dnsEx, gai, con, wsaCon, g_router);
    if (g_titleArtemis)
        wl_log("allnet: PowerOn uri/host is Artemis %s (title :80 -> :%d, Aime :22345)", g_titleUri, g_titleHostPort);
    HANDLE t = CreateThread(NULL, 0, server_thread, NULL, 0, NULL);
    if (t)
        CloseHandle(t);
    t = CreateThread(NULL, 0, aime_server, NULL, 0, NULL);
    if (t)
        CloseHandle(t);
}
