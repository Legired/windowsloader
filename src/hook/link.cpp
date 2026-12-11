// windowsloader - runs Windows arcade games with emulated cabinet hardware
// Copyright (C) 2026 Benjamin Maurin - njz3
// License: GNU General Public License version 3 (GPL v3)
//
// This program is free software: you can redistribute it and/or modify it under the terms of
// the GNU General Public License version 3 as published by the Free Software Foundation.
// It is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even
// the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the LICENSE
// file for the full text. The author reserves the right to change the license of this code.

// The link (link.h): [Game.<name>] LINK lists the cabinets' PCs (their real addresses), the same
// line on each; CABINET is this one's number (0: its PC's place in LINK). The game's own sockets
// (its import table) then talk to those PCs only, at their real addresses:
//   sendto a broadcast (255.255.255.255, x.x.x.255)  -> each PC of LINK (its own too), the same port
//   sendto, connect a PC of LINK, or 127.x           -> as asked
//   sendto, connect any other address                -> refused, as system.cpp does without LINK
//   recvfrom another address                         -> not heard (the next datagram read)
//   getpeername, GetAcceptExSockaddrs                -> a PC of LINK as the game knows it
//   the PC's cards (WSAIoctl SIO_GET_INTERFACE_LIST, GetAdaptersInfo, GetAdaptersAddresses)
//                                                    -> the card holding this PC's address of LINK,
//                                                       and the loopback (a cabinet's VPN left out)
//   gethostbyname of the PC's own name               -> its address of LINK alone
//   gethostname (wl_link_name_is_address)            -> its address of LINK as text
// and Windows' DirectPlay's (dpnet.dll: wl_link_dpnet) the same cards and the same name.
// A datagram to a multicast group (Storm Racer G's 234.7.7.7) goes to each PC of LINK, as a
// broadcast does.
// A broadcast to a port where the game has several UDP sockets (GRID: its party's LAN discovery
// server and its session on 12001) goes as a broadcast on LINK's network: a datagram sent to a PC
// reaches only one of them, a broadcast each.
// A game whose cabinets have addresses of their own (wl_link_virtual_net: net.k for cabinet k, or
// from another first host) has them translated both ways: they are LINK's PCs, net.255 a broadcast.
// The log notes each bind, listen, connect and accept, the first packets with each PC on each
// local port (ports, size, first bytes), counts the traffic with each PC every 10 s, and the TCP connections that end.
// Its calls go through system.cpp's hooks as windowsloader's own, which let them by.

#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game.h"
#include "hooks.h"
#include "link.h"
#include "log.h"

#define LINK_MAX 8

static int g_count, g_cabinet = 1;
static ULONG g_address[LINK_MAX]; // network order, cabinet 1's first
static ULONG g_virtualNet;        // a game's own addresses (wl_link_virtual_net): their first three bytes, network order; 0 none
static int g_virtualFirst = 1;    // the host of cabinet 1 there (wl_link_virtual_net_from)
static int g_nameIsAddress;       // wl_link_name_is_address
static int g_nameVirtual;         // wl_link_virtual_name

int wl_link_count(void)
{
    return g_count;
}

int wl_link_cabinet(void)
{
    return g_cabinet;
}

ULONG wl_link_ip(int k)
{
    return k >= 1 && k <= g_count ? g_address[k - 1] : 0;
}

static int link_auto(void);

static int link_read(void);

int wl_link_number(void)
{
    // LINK = AUTO: no search here (it would make this process a cabinet of its own): 0
    char list[16];
    wl_game_option("LINK", list, sizeof list);
    const char *word = list + strspn(list, " \t");
    if (!_strnicmp(word, "AUTO", 4))
        return 0;
    if (g_count) // read already by this process (wl_link_settings): not read again under the link
        return g_cabinet;
    return link_read() ? g_cabinet : 0;
}

int wl_link_auto_only(void)
{
    g_count = 0;
    return link_auto() ? g_count : 0;
}

int wl_link_address(int k, char *buf, size_t size)
{
    if (k < 1 || k > g_count)
        return 0;
    wl_ip_text(g_address[k - 1], buf, size);
    return 1;
}

static void link_patch(HMODULE exe);
static int link_auto(void);

// [Game.<name>] LINK and CABINET read: LINK's PCs and this cabinet's number (LINK = AUTO: found on
// the network). Returns the cabinets' count, 0 alone
static int link_read(void)
{
    char list[256];
    wl_game_option("LINK", list, sizeof list);
    char *word = list + strspn(list, " \t");
    word[strcspn(word, " \t\r\n;")] = 0;
    if (!_stricmp(word, "OFF") || !_stricmp(word, "SOLO") || !_stricmp(word, "0"))
        list[0] = 0; // alone, said so (the launcher's Solo)
    else if (!_stricmp(word, "AUTO"))
    {
        g_count = 0;
        return link_auto() ? g_count : 0;
    }
    int cabinet = wl_game_option_int("CABINET");
    g_count = 0;
    char *next = NULL;
    for (char *p = strtok_s(list, ",; ", &next); p && g_count < LINK_MAX; p = strtok_s(NULL, ",; ", &next))
    {
        unsigned b[4];
        char end;
        if (sscanf_s(p, "%u.%u.%u.%u%c", &b[0], &b[1], &b[2], &b[3], &end, 1) != 4 || b[0] > 255 || b[1] > 255 || b[2] > 255 || b[3] > 255 ||
            !b[0])
            wl_log("link: \"%s\" is not an address, left out", p);
        else
            g_address[g_count++] = b[0] | b[1] << 8 | b[2] << 16 | b[3] << 24;
    }
    if (g_count && cabinet < 1)
    {
        // The first of LINK's addresses this PC's cards have, read from their table: called from
        // DllMain, where Winsock must not be started (WSAStartup loads its providers)
        typedef DWORD(WINAPI * Table)(PMIB_IPADDRTABLE, PULONG, BOOL);
        wl_busy_enter(); // the PC's own table, not netenv.cpp's
        HMODULE iphlp = GetModuleHandleW(L"iphlpapi.dll");
        if (!iphlp)
            iphlp = LoadLibraryW(L"iphlpapi.dll");
        Table table = iphlp ? (Table)GetProcAddress(iphlp, "GetIpAddrTable") : NULL;
        ULONG size = 0;
        MIB_IPADDRTABLE *t = NULL;
        if (table && table(NULL, &size, FALSE) == ERROR_INSUFFICIENT_BUFFER && (t = (MIB_IPADDRTABLE *)malloc(size)) != NULL &&
            table(t, &size, FALSE) == NO_ERROR)
            for (int i = 0; i < g_count && cabinet < 1; i++)
                for (DWORD k = 0; k < t->dwNumEntries && cabinet < 1; k++)
                    if (t->table[k].dwAddr == g_address[i] && !(t->table[k].wType & (MIB_IPADDR_DISCONNECTED | MIB_IPADDR_DELETED)))
                        cabinet = i + 1;
        free(t);
        wl_busy_leave();
        if (cabinet < 1)
            wl_log("link: none of LINK's addresses is this PC's (CABINET not set): the cabinet stays alone");
    }
    if (g_count && (cabinet < 1 || cabinet > g_count))
    {
        if (cabinet >= 1)
            wl_log("link: CABINET %d is not one of LINK's %d addresses: the cabinet stays alone", cabinet, g_count);
        g_count = 0;
    }
    g_cabinet = g_count ? cabinet : 1;
    char t[20];
    if (g_count)
        wl_log("link: cabinet %d of %d, its PC %s", g_cabinet, g_count, wl_ip_text(g_address[g_cabinet - 1], t, sizeof t));
    return g_count;
}

int wl_link_settings(HMODULE exe)
{
    if (link_read())
    {
        wl_log("link: the game talks to LINK's PCs only (and the servers the user named)");
        link_patch(exe);
    }
    return g_count;
}

// ------------------------------------------------------------------------------
// LINK = AUTO: the cabinets running the game find each other
// ------------------------------------------------------------------------------
// No addresses to write and no number to give: each cabinet started with LINK = AUTO says on its
// network (a broadcast on UDP AUTO_PORT, from the PC's card that has a gateway, VPNs left out)
// "WLLINK1 <its game's section> <its own random tag> <its number, 0 while it chooses> <1 chosen>",
// every 250 ms while it chooses (LINK_WAIT ms, 2500 by default), then every second for as long as
// the game runs. Its number: the smallest of 1..max (the game's CABINET's maximum, Sega Rally 3: 4)
// that no running cabinet has, the cabinets choosing at the same time taking the free numbers in
// the order of their addresses (then tags). So 1 and 4 running are 1 and 2; one started later gets
// the smallest free number, whatever the order. Cabinet k's PC is LINK's PC k, known as soon as it
// says it (a cabinet started later is added to the others' while they run); a number nobody has has
// no PC. The game's own cabinet number (Sega Rally 3's CabinetID) is that number.

#define AUTO_PORT 50765
#define AUTO_PEERS 16

static struct
{
    ULONG ip;
    unsigned tag;
    int id, chosen;
    DWORD seen;
} g_peers[AUTO_PEERS];
static int g_peerCount;
static SOCKET g_autoSocket = INVALID_SOCKET;
static unsigned g_autoTag;
static int g_autoMax;
static ULONG g_autoMine, g_autoMask;
static char g_autoGame[64];

// The card the cabinets share: an Ethernet or Wi-Fi card with an IPv4 address, a gateway's first,
// a private address's next; VPNs and virtual cards left out. [Game.<name>] LINK_NET (192.168.1)
// picks the card whose address starts so
static ULONG ip_value(const char *text);

static int auto_card(void)
{
    typedef DWORD(WINAPI * InfoFn)(PIP_ADAPTER_INFO, PULONG);
    HMODULE iphlp = LoadLibraryW(L"iphlpapi.dll");
    InfoFn info = iphlp ? (InfoFn)GetProcAddress(iphlp, "GetAdaptersInfo") : NULL;
    char want[32];
    wl_game_option("LINK_NET", want, sizeof want);
    ULONG size = 0;
    if (!info || info(NULL, &size) != ERROR_BUFFER_OVERFLOW)
        return 0;
    IP_ADAPTER_INFO *list = (IP_ADAPTER_INFO *)malloc(size);
    int best = -1;
    if (list && info(list, &size) == NO_ERROR)
        for (IP_ADAPTER_INFO *a = list; a; a = a->Next)
        {
            static const char *virt[] = {"vpn", "teamviewer", "virtual", "hyper-v", "vmware", "virtualbox", "tap-", "tap ", "tailscale",
                                         "zerotier", "radmin", "hamachi", "wireguard", "loopback", "bluetooth", "wintun", "npcap"};
            char desc[sizeof a->Description];
            strncpy_s(desc, a->Description, _TRUNCATE);
            _strlwr_s(desc);
            int skip = a->Type != MIB_IF_TYPE_ETHERNET && a->Type != IF_TYPE_IEEE80211;
            for (size_t v = 0; v < sizeof virt / sizeof *virt && !skip; v++)
                skip = strstr(desc, virt[v]) != NULL;
            for (IP_ADDR_STRING *ip = &a->IpAddressList; ip && !skip; ip = ip->Next)
            {
                ULONG addr = ip_value(ip->IpAddress.String), mask = ip_value(ip->IpMask.String);
                if (!addr || (addr & 0xFF) == 127 || (addr & 0xFFFF) == 0xFEA9 || !mask)
                    continue;
                int score = 1;
                if (strcmp(a->GatewayList.IpAddress.String, "0.0.0.0") && a->GatewayList.IpAddress.String[0])
                    score += 4;
                if ((addr & 0xFF) == 10 || (addr & 0xFFFF) == 0xA8C0 || ((addr & 0xFF) == 172 && (addr >> 8 & 0xF0) == 16))
                    score += 2;
                if (want[0])
                    score = !strncmp(ip->IpAddress.String, want, strlen(want)) ? score + 100 : 0;
                wl_log("link: card \"%s\" %s/%s, gateway %s%s", a->Description, ip->IpAddress.String, ip->IpMask.String,
                       a->GatewayList.IpAddress.String, score ? "" : " (not LINK_NET)");
                if (score > best)
                {
                    best = score;
                    g_autoMine = addr;
                    g_autoMask = mask;
                }
            }
        }
    free(list);
    return best > 0;
}

// "192.168.1.4" in network order; 0 not an address
static ULONG ip_value(const char *text)
{
    unsigned b[4];
    char end;
    if (sscanf_s(text, "%u.%u.%u.%u%c", &b[0], &b[1], &b[2], &b[3], &end, 1) != 4 || b[0] > 255 || b[1] > 255 || b[2] > 255 || b[3] > 255)
        return 0;
    return b[0] | b[1] << 8 | b[2] << 16 | b[3] << 24;
}

static void auto_say(int id, int chosen)
{
    char msg[128];
    int n = snprintf(msg, sizeof msg, "WLLINK1 %s %u %d %d", g_autoGame, g_autoTag, id, chosen);
    sockaddr_in to = {};
    to.sin_family = AF_INET;
    to.sin_port = htons(AUTO_PORT);
    to.sin_addr.s_addr = g_autoMine | ~g_autoMask;
    sendto(g_autoSocket, msg, n, 0, (const sockaddr *)&to, sizeof to);
}

// What the others said within ms; the cabinet whose number changed returned (its index), -1 none
static int auto_hear(int ms)
{
    fd_set set;
    FD_ZERO(&set);
    FD_SET(g_autoSocket, &set);
    timeval tv = {ms / 1000, ms % 1000 * 1000};
    if (select(0, &set, NULL, NULL, &tv) <= 0)
        return -1;
    char msg[160], game[64];
    sockaddr_in from = {};
    int len = sizeof from;
    int n = recvfrom(g_autoSocket, msg, sizeof msg - 1, 0, (sockaddr *)&from, &len);
    if (n <= 0)
        return -1;
    msg[n] = 0;
    unsigned tag;
    int id, chosen;
    if (sscanf_s(msg, "WLLINK1 %63s %u %d %d", game, (unsigned)sizeof game, &tag, &id, &chosen) != 4 || _stricmp(game, g_autoGame) ||
        tag == g_autoTag || (from.sin_addr.s_addr & g_autoMask) != (g_autoMine & g_autoMask))
        return -1;
    int i = 0;
    while (i < g_peerCount && g_peers[i].tag != tag)
        i++;
    if (i == g_peerCount)
    {
        if (g_peerCount == AUTO_PEERS)
            return -1;
        g_peerCount++;
        g_peers[i].id = -1;
    }
    int changed = g_peers[i].id != id || g_peers[i].chosen != chosen || g_peers[i].ip != from.sin_addr.s_addr;
    g_peers[i].ip = from.sin_addr.s_addr;
    g_peers[i].tag = tag;
    g_peers[i].id = id;
    g_peers[i].chosen = chosen;
    g_peers[i].seen = GetTickCount();
    return changed ? i : -1;
}

static int auto_alive(int i)
{
    return GetTickCount() - g_peers[i].seen < 3500;
}

// The order of the cabinets choosing at the same time: their addresses, then their tags
static int auto_before(ULONG ipA, unsigned tagA, ULONG ipB, unsigned tagB)
{
    return ntohl(ipA) != ntohl(ipB) ? ntohl(ipA) < ntohl(ipB) : tagA < tagB;
}

static int auto_choose(void)
{
    int taken[LINK_MAX + 1] = {}, rank = 0;
    for (int i = 0; i < g_peerCount; i++)
        if (auto_alive(i) && g_peers[i].chosen && g_peers[i].id >= 1 && g_peers[i].id <= g_autoMax)
            taken[g_peers[i].id] = 1;
        else if (auto_alive(i) && !g_peers[i].chosen && auto_before(g_peers[i].ip, g_peers[i].tag, g_autoMine, g_autoTag))
            rank++;
    for (int k = 1; k <= g_autoMax; k++)
        if (!taken[k] && rank-- == 0)
            return k;
    return 0;
}

static DWORD WINAPI auto_thread(void *)
{
    wl_busy_enter(); // its sockets windowsloader's own (system.cpp's hooks let them by)
    DWORD said = 0, answered = 0;
    int clashes = 0;
    for (;;)
    {
        DWORD now = GetTickCount();
        if (now - said >= 1000)
        {
            auto_say(g_cabinet, 1);
            said = now;
        }
        int i = auto_hear(250);
        if (i < 0)
            continue;
        char t[20];
        int k = g_peers[i].id;
        if (!g_peers[i].chosen)
        {
            if (GetTickCount() - answered >= 200) // a cabinet choosing hears this one's number at once
            {
                auto_say(g_cabinet, 1);
                answered = GetTickCount();
            }
        }
        else if (k == g_cabinet && clashes++ < 5)
            wl_log("link: %s says it is cabinet %d too (started at the same time?): restart one of them",
                   wl_ip_text(g_peers[i].ip, t, sizeof t), k);
        else if (k >= 1 && k <= g_count && g_address[k - 1] != g_peers[i].ip)
        {
            // Its PC's former number (restarted with another) forgotten, then its new one
            for (int j = 0; j < g_count; j++)
                if (j != g_cabinet - 1 && g_address[j] == g_peers[i].ip)
                    InterlockedExchange((volatile LONG *)&g_address[j], 0);
            InterlockedExchange((volatile LONG *)&g_address[k - 1], (LONG)g_peers[i].ip);
            wl_log("link: cabinet %d is %s", k, wl_ip_text(g_peers[i].ip, t, sizeof t));
        }
    }
}

static int link_auto(void)
{
    g_autoMax = 0;
    for (int i = 0; i < wl_game_option_count(); i++)
        if (!_stricmp(wl_game_option_at(i)->key, "CABINET"))
            g_autoMax = wl_game_option_at(i)->max;
    if (g_autoMax < 2 || g_autoMax > LINK_MAX)
        g_autoMax = LINK_MAX;
    strncpy_s(g_autoGame, wl_game_option_section(), _TRUNCATE);
    for (char *c = g_autoGame; *c; c++)
        if (*c == ' ')
            *c = '_';
    int wait = wl_game_option_int("LINK_WAIT");
    if (wait < 500 || wait > 30000)
        wait = 2500;

    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    wl_busy_enter();
    char t[20];
    if (!auto_card())
    {
        wl_log("link: LINK = AUTO but no network card for it: the cabinet stays alone");
        wl_busy_leave();
        return 0;
    }
    g_autoSocket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    BOOL on = TRUE;
    setsockopt(g_autoSocket, SOL_SOCKET, SO_BROADCAST, (const char *)&on, sizeof on);
    setsockopt(g_autoSocket, SOL_SOCKET, SO_REUSEADDR, (const char *)&on, sizeof on); // two games on one PC (a test)
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_port = htons(AUTO_PORT);
    if (g_autoSocket == INVALID_SOCKET || bind(g_autoSocket, (const sockaddr *)&a, sizeof a))
    {
        wl_log("link: LINK = AUTO: UDP port %d not opened (%d): the cabinet stays alone", AUTO_PORT, WSAGetLastError());
        wl_busy_leave();
        return 0;
    }
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    g_autoTag = (unsigned)(c.LowPart ^ GetCurrentProcessId() << 16 ^ GetTickCount() * 2654435761u);
    wl_log("link: LINK = AUTO on %s, UDP %d: the cabinets running %s found for %d ms (up to %d)", wl_ip_text(g_autoMine, t, sizeof t), AUTO_PORT,
           g_autoGame, wait, g_autoMax);

    // Choosing: heard for wait ms, then a number; kept when no cabinet before it in the order has
    // said the same in the next 600 ms
    DWORD start = GetTickCount(), said = 0;
    int id = 0;
    for (int round = 0; round < 4; round++)
    {
        while (GetTickCount() - start < (DWORD)wait)
        {
            if (GetTickCount() - said >= 250)
            {
                auto_say(0, 0);
                said = GetTickCount();
            }
            auto_hear(50);
        }
        id = auto_choose();
        if (!id)
            break;
        int clash = 0;
        for (DWORD t0 = GetTickCount(); GetTickCount() - t0 < 600 && !clash;)
        {
            if (GetTickCount() - said >= 150)
            {
                auto_say(id, 1);
                said = GetTickCount();
            }
            int i = auto_hear(50);
            clash = i >= 0 && g_peers[i].chosen && g_peers[i].id == id &&
                    auto_before(g_peers[i].ip, g_peers[i].tag, g_autoMine, g_autoTag);
        }
        if (!clash)
            break;
        wl_log("link: cabinet %d taken at the same time by another, chosen again", id);
        id = 0;
        start = GetTickCount() - (DWORD)wait + 300;
    }
    if (!id)
    {
        wl_log("link: LINK = AUTO: no free number among 1..%d: the cabinet stays alone", g_autoMax);
        closesocket(g_autoSocket);
        wl_busy_leave();
        return 0;
    }
    g_count = g_autoMax;
    g_cabinet = id;
    memset(g_address, 0, sizeof g_address);
    g_address[id - 1] = g_autoMine;
    int others = 0;
    for (int i = 0; i < g_peerCount; i++)
        if (auto_alive(i) && g_peers[i].chosen && g_peers[i].id >= 1 && g_peers[i].id <= g_count && g_peers[i].id != id)
        {
            g_address[g_peers[i].id - 1] = g_peers[i].ip;
            others++;
        }
    wl_busy_leave();
    char line[300];
    int at = snprintf(line, sizeof line, "link: AUTO: this cabinet is %d (%s)", id, wl_ip_text(g_autoMine, t, sizeof t));
    for (int k = 1; k <= g_count; k++)
        if (k != id && g_address[k - 1])
            at += snprintf(line + at, sizeof line - at, ", cabinet %d %s", k, wl_ip_text(g_address[k - 1], t, sizeof t));
    wl_log("%s%s", line, others ? "" : ", alone for now (the others added when they start)");
    HANDLE th = CreateThread(NULL, 0, auto_thread, NULL, 0, NULL);
    if (th)
        CloseHandle(th);
    return 1;
}

// ------------------------------------------------------------------------------
// Addresses and the log
// ------------------------------------------------------------------------------

static int is_inet(const sockaddr *a, int len)
{
    return a && len >= (int)sizeof(sockaddr_in) && a->sa_family == AF_INET;
}

// The PC of LINK an address is, 1.., 0 for none (LINK = AUTO: a cabinet not running has no address)
static int pc_of(ULONG ip)
{
    for (int i = 0; i < g_count; i++)
        if (g_address[i] && g_address[i] == ip)
            return i + 1;
    return 0;
}

static int local(ULONG ip)
{
    return (ip & 0xFF) == 127 || !ip;
}

static int broadcast(ULONG ip)
{
    return ip == INADDR_BROADCAST || (ip >> 24) == 0xFF;
}

// 224.0.0.0 to 239.255.255.255 (Storm Racer G finds its cabinets on 234.7.7.7)
static int multicast(ULONG ip)
{
    return (ip & 0xF0) == 0xE0;
}

void wl_link_virtual_net_from(const char *net, int first)
{
    unsigned b[3];
    g_virtualNet = net && sscanf_s(net, "%u.%u.%u", &b[0], &b[1], &b[2]) == 3 ? (b[0] | b[1] << 8 | b[2] << 16) : 0;
    g_virtualFirst = first >= 1 && first + g_count <= 255 ? first : 1;
    if (g_virtualNet && g_count && g_virtualFirst == 1)
        wl_log("link: the game's own addresses %s.k: cabinet k is LINK's PC k", net);
    else if (g_virtualNet && g_count)
        wl_log("link: the game's own addresses %s.%d to %s.%d: LINK's PCs 1 to %d", net, g_virtualFirst, net, g_virtualFirst + g_count - 1, g_count);
}

void wl_link_virtual_net(const char *net)
{
    wl_link_virtual_net_from(net, 1);
}

// The cabinet a host of the game's network is, 1.. (0 for none)
static int virtual_cabinet(ULONG ip)
{
    int k = (int)(ip >> 24) - g_virtualFirst + 1;
    return k >= 1 && k <= g_count ? k : 0;
}

// The game's address of cabinet k: LINK's PC k (net.255: the broadcast); others as they are
static ULONG to_real(ULONG ip)
{
    if (!g_virtualNet || (ip & 0x00FFFFFF) != g_virtualNet)
        return ip;
    if (ip >> 24 == 255)
        return INADDR_BROADCAST;
    int k = virtual_cabinet(ip);
    return k && g_address[k - 1] ? g_address[k - 1] : ip;
}

// LINK's PC k as the game knows it
static void to_game(sockaddr *a)
{
    sockaddr_in *in = (sockaddr_in *)a;
    int pc = g_virtualNet ? pc_of(in->sin_addr.s_addr) : 0;
    if (pc)
        in->sin_addr.s_addr = g_virtualNet | (ULONG)(g_virtualFirst + pc - 1) << 24;
}

int wl_link_pc_of(ULONG ip)
{
    return pc_of(ip);
}

// The shop's server (TITLE_HOST, ArcServer) on the PC of one of LINK's cabinets: the same address
// as that cabinet. The ports the game sent to or connected to there (wl_link_server_used) are the
// server's: what comes from them stays the server's (p_recvfrom, p_getpeername), not the cabinet's
static volatile LONG g_serverEnd[32]; // ports (network order), with their addresses
static volatile LONG g_serverEndIp[32];
static volatile LONG g_serverEnds;

void wl_link_server_used(const sockaddr *a, int len)
{
    if (!g_count || !a || len < (int)sizeof(sockaddr_in) || a->sa_family != AF_INET)
        return;
    const sockaddr_in *in = (const sockaddr_in *)a;
    if (!pc_of(in->sin_addr.s_addr) || !wl_system_is_server(in->sin_addr.s_addr))
        return;
    LONG n = g_serverEnds < 32 ? g_serverEnds : 32;
    for (LONG i = 0; i < n; i++)
        if (g_serverEndIp[i] == (LONG)in->sin_addr.s_addr && g_serverEnd[i] == (LONG)in->sin_port)
            return;
    LONG i = InterlockedIncrement(&g_serverEnds) - 1;
    if (i >= 32)
        return;
    g_serverEnd[i] = in->sin_port;
    g_serverEndIp[i] = (LONG)in->sin_addr.s_addr;
    char t[20];
    wl_log("link: %s:%u is the shop's server (on the PC of cabinet %d): its answers keep its address", wl_ip_text(in->sin_addr.s_addr, t, sizeof t),
           ntohs(in->sin_port), pc_of(in->sin_addr.s_addr));
}

static int server_end(const sockaddr *a)
{
    const sockaddr_in *in = (const sockaddr_in *)a;
    LONG n = g_serverEnds < 32 ? g_serverEnds : 32;
    for (LONG i = 0; i < n; i++)
        if (g_serverEndIp[i] == (LONG)in->sin_addr.s_addr && g_serverEnd[i] == (LONG)in->sin_port)
            return 1;
    return 0;
}

ULONG wl_link_to_real(ULONG ip)
{
    return to_real(ip);
}

void wl_link_to_game(sockaddr_in *a)
{
    to_game((sockaddr *)a);
}

static volatile LONG g_sent[LINK_MAX], g_sentBytes[LINK_MAX], g_got[LINK_MAX], g_gotBytes[LINK_MAX];

static void count(int pc, int sent, int bytes)
{
    if (pc < 1 || pc > LINK_MAX || bytes < 0)
        return;
    InterlockedIncrement(sent ? &g_sent[pc - 1] : &g_got[pc - 1]);
    InterlockedExchangeAdd(sent ? &g_sentBytes[pc - 1] : &g_gotBytes[pc - 1], bytes);
    static volatile LONG last;
    LONG now = (LONG)GetTickCount(), was = last;
    if (now - was < 10000 || InterlockedCompareExchange(&last, now, was) != was)
        return;
    char line[600];
    int at = snprintf(line, sizeof line, "link: traffic since the last count:");
    for (int i = 0; i < g_count && at < (int)sizeof line; i++)
        if (g_address[i]) // LINK = AUTO: a number nobody has left out
            at += snprintf(line + at, sizeof line - at, " cabinet %d: sent %ld (%ld bytes), received %ld (%ld bytes);", i + 1,
                       InterlockedExchange(&g_sent[i], 0), InterlockedExchange(&g_sentBytes[i], 0), InterlockedExchange(&g_got[i], 0),
                       InterlockedExchange(&g_gotBytes[i], 0));
    wl_log("%s", line);
}

// The first packets with each PC, each way and on each local port (a game's later sessions open
// ports of their own: DiRT Showdown's race on 1000 after its cabinets' 1001): ports, size, first 32 bytes
#define LINK_PORTS 16
static void packet(const char *what, int pc, const sockaddr_in *peer, SOCKET s, const char *data, int n)
{
    static volatile LONG ports[LINK_MAX][2][LINK_PORTS], logged[LINK_MAX][2][LINK_PORTS];
    if (pc < 1 || pc > LINK_MAX)
        return;
    sockaddr_in me = {};
    int len = sizeof me;
    wl_busy_enter();
    getsockname(s, (sockaddr *)&me, &len);
    wl_busy_leave();
    // 0: a free slot; Windows' temporary ports (49152 and up, a socket of its own for each of
    // Showdown's broadcasts) all in one
    LONG port = ntohs(me.sin_port) >= 49152 ? 49152 : ntohs(me.sin_port) + 1;
    int way = what[0] == 's', i = 0;
    for (; i < LINK_PORTS; i++)
    {
        LONG was = InterlockedCompareExchange(&ports[pc - 1][way][i], port, 0);
        if (!was || was == port)
            break;
    }
    if (i == LINK_PORTS || InterlockedIncrement(&logged[pc - 1][way][i]) > 25)
        return;
    char hex[3 * 32 + 1] = "", t[20];
    for (int i = 0; data && i < n && i < 32; i++)
        snprintf(hex + 3 * i, sizeof hex - 3 * i, "%02x ", (unsigned char)data[i]);
    // A text (Wasteland Racers' "Host Election:3232235780"): up to its end or 80 characters
    int text = 0;
    while (data && text < n && text < 80 && data[text] >= 0x20 && data[text] < 0x7F)
        text++;
    if (text >= 8 && (text == n || text == 80 || !data[text]))
        wl_log("link: %s cabinet %d (%s:%u), local port %u: %d bytes \"%.*s\"", what, pc, wl_ip_text(peer->sin_addr.s_addr, t, sizeof t),
               ntohs(peer->sin_port), ntohs(me.sin_port), n, text, data);
    else
        wl_log("link: %s cabinet %d (%s:%u), local port %u: %d bytes %s", what, pc, wl_ip_text(peer->sin_addr.s_addr, t, sizeof t), ntohs(peer->sin_port),
               ntohs(me.sin_port), n, hex);
}

void wl_link_traffic(const char *what, int pc, const sockaddr_in *peer, SOCKET s, const char *data, int n)
{
    count(pc, what[0] == 's', n);
    packet(what, pc, peer, s, data, n);
}

static void refused(const char *what, const sockaddr_in *a)
{
    static volatile LONG logged;
    char t[20];
    if (InterlockedIncrement(&logged) <= 30)
        wl_log("link: %s %s:%u refused: not a PC of LINK", what, wl_ip_text(a->sin_addr.s_addr, t, sizeof t), ntohs(a->sin_port));
}

// TCP sockets with a PC of LINK, for the counts and the ends
#define SOCKETS 64
static struct
{
    volatile SOCKET s;
    volatile LONG pc;
} g_sockets[SOCKETS];

static void socket_pc(SOCKET s, int pc)
{
    for (int i = 0; i < SOCKETS; i++)
        if (!g_sockets[i].pc || g_sockets[i].s == s)
        {
            g_sockets[i].s = s;
            g_sockets[i].pc = pc;
            return;
        }
}

static int pc_socket(SOCKET s)
{
    for (int i = 0; i < SOCKETS; i++)
        if (g_sockets[i].pc && g_sockets[i].s == s)
            return g_sockets[i].pc;
    return 0;
}

// The game's UDP sockets bound, and their ports
static struct
{
    volatile SOCKET s;
    volatile LONG port; // 0: a free slot
} g_udp[SOCKETS];

static int udp_socket(SOCKET s)
{
    int type = 0, len = sizeof type;
    wl_busy_enter();
    int r = getsockopt(s, SOL_SOCKET, SO_TYPE, (char *)&type, &len);
    wl_busy_leave();
    return !r && type == SOCK_DGRAM;
}

static void udp_bound(SOCKET s, int port)
{
    for (int i = 0; i < SOCKETS; i++)
        if (!g_udp[i].port || g_udp[i].s == s)
        {
            g_udp[i].s = s;
            g_udp[i].port = port;
            return;
        }
}

static int udp_closed(SOCKET s)
{
    int port = 0;
    for (int i = 0; i < SOCKETS; i++)
        if (g_udp[i].port && g_udp[i].s == s)
        {
            port = g_udp[i].port;
            g_udp[i].port = 0;
        }
    return port;
}

static int udp_sockets(int port)
{
    int n = 0;
    for (int i = 0; i < SOCKETS; i++)
        n += g_udp[i].port == port;
    return n;
}

// The broadcast address of this PC's card of LINK (192.168.1.255); 0 not found
static ULONG g_netMask; // that card's network mask
static ULONG link_broadcast(void)
{
    static ULONG found;
    static volatile LONG done;
    if (InterlockedExchange(&done, 1))
        return found;
    typedef DWORD(WINAPI * Table)(PMIB_IPADDRTABLE, PULONG, BOOL);
    HMODULE iphlp = LoadLibraryW(L"iphlpapi.dll");
    Table table = iphlp ? (Table)GetProcAddress(iphlp, "GetIpAddrTable") : NULL;
    ULONG size = 0;
    if (table && table(NULL, &size, FALSE) == ERROR_INSUFFICIENT_BUFFER)
    {
        MIB_IPADDRTABLE *t = (MIB_IPADDRTABLE *)malloc(size);
        if (t && table(t, &size, FALSE) == NO_ERROR)
            for (DWORD i = 0; i < t->dwNumEntries; i++)
                if (t->table[i].dwAddr == g_address[g_cabinet - 1])
                {
                    g_netMask = t->table[i].dwMask;
                    found = t->table[i].dwAddr | ~g_netMask;
                }
        free(t);
    }
    char a[20], b[20];
    wl_log("link: this PC's card of LINK (%s): its network's broadcast %s", wl_ip_text(g_address[g_cabinet - 1], a, sizeof a),
           found ? wl_ip_text(found, b, sizeof b) : "not found");
    return found;
}

// The game's code that called a hook (first, its return address) and, when the stack's frames
// lead back to it, the code that called that one: "GRID.exe+0x2e150 < GRID.exe+0x2c9b1"
static __declspec(noinline) const char *callers(const void *first, char *buf, size_t size)
{
    void *calls[3];
    USHORT n = RtlCaptureStackBackTrace(2, 3, calls, NULL);
    char where[96];
    int at = snprintf(buf, size, "%s", wl_where(first, where, sizeof where));
    for (USHORT i = 1; n && calls[0] == first && i < n && at < (int)size; i++)
        at += snprintf(buf + at, size - at, " < %s", wl_where(calls[i], where, sizeof where));
    return buf;
}

static void tcp_end(SOCKET s, int pc, const char *what, DWORD err)
{
    static volatile LONG logged;
    if (InterlockedIncrement(&logged) <= 100)
        wl_log("link: TCP with cabinet %d (socket %Iu): %s (%lu)", pc, (ULONG_PTR)s, what, err);
}

// ------------------------------------------------------------------------------
// The game's sockets
// ------------------------------------------------------------------------------

// ------------------------------------------------------------------------------
// The other cabinets as peers (wl_link_settings_peers): the game's sockets stay system.cpp's
// ------------------------------------------------------------------------------
// Initial D 6, 7 and 8: the shop's server box (TITLE_HOST) found by a broadcast, its servers'
// ports taken to ArcServer's (wl_system_port_map), the cabinet's card (netenv.cpp) and the
// connections allnet.cpp routes all stay as they are. Only what the game hears is made the link's:
// a datagram or a connection from LINK's PC k comes from the cabinet's address net.(first + k - 1);
// system.cpp sends the game's datagrams to LINK's PCs (wl_system_lan_peers), allnet.cpp connects.

static int(WSAAPI *o_peerRecvfrom)(SOCKET, char *, int, int, sockaddr *, int *);
static int WSAAPI p_recvfrom(SOCKET s, char *buf, int n, int flags, sockaddr *from, int *fromLen)
{
    int r = o_peerRecvfrom(s, buf, n, flags, from, fromLen);
    if (r < 0 || !g_count || !from || !fromLen || !is_inet(from, *fromLen))
        return r;
    if (wl_system_one_pc_from((sockaddr_in *)from)) // the shop's server's, by the cabinet's way out
        return r;
    int pc = pc_of(((const sockaddr_in *)from)->sin_addr.s_addr);
    if (pc && !server_end(from))
    {
        DWORD err = WSAGetLastError();
        count(pc, 0, r);
        packet("received from", pc, (const sockaddr_in *)from, s, buf, r);
        to_game(from);
        WSASetLastError(err);
    }
    return r;
}

static SOCKET(WSAAPI *o_peerAccept)(SOCKET, sockaddr *, int *);
static SOCKET WSAAPI p_accept(SOCKET s, sockaddr *a, int *len)
{
    SOCKET r = o_peerAccept(s, a, len);
    if (r == INVALID_SOCKET || !g_count || !a || !len || !is_inet(a, *len))
        return r;
    int pc = pc_of(((const sockaddr_in *)a)->sin_addr.s_addr);
    if (pc)
    {
        char t[20];
        wl_log("link: accept cabinet %d (%s:%u)", pc, wl_ip_text(((const sockaddr_in *)a)->sin_addr.s_addr, t, sizeof t),
               ntohs(((const sockaddr_in *)a)->sin_port));
        to_game(a);
    }
    return r;
}

static int(WSAAPI *o_peerGetpeername)(SOCKET, sockaddr *, int *);
static int WSAAPI p_getpeername(SOCKET s, sockaddr *a, int *len)
{
    int r = o_peerGetpeername(s, a, len);
    if (!r && g_count && len && is_inet(a, *len) && !server_end(a))
        to_game(a);
    return r;
}

static int patch(HMODULE exe, const char *dll, int ordinal, const char *name, void *fn, void **original);

int wl_link_settings_peers(HMODULE exe, const char *net, int first)
{
    if (!link_read())
        return 0;
    wl_link_virtual_net_from(net, first);
    int a = patch(exe, "WS2_32.dll", 17, "recvfrom", (void *)p_recvfrom, (void **)&o_peerRecvfrom);
    int b = patch(exe, "WS2_32.dll", 1, "accept", (void *)p_accept, (void **)&o_peerAccept);
    int c = patch(exe, "WS2_32.dll", 5, "getpeername", (void *)p_getpeername, (void **)&o_peerGetpeername);
    wl_log("link: LINK's PCs are the game's peers, its other sockets as they were (recvfrom %d, accept %d, getpeername %d)", a, b, c);
    wl_system_lan_peers(1);
    return g_count;
}

void wl_link_peer_sent(int pc, const sockaddr_in *to, SOCKET s, const char *data, int n)
{
    if (pc < 1 || pc > g_count)
        return;
    count(pc, 1, n);
    packet("sent to", pc, to, s, data, n);
}

static int(WSAAPI *o_bind)(SOCKET, const sockaddr *, int);
// The cabinets of a link on one PC (a test: LINK's addresses 127.x, each cabinet its own): each
// game's socket bound to any address (0.0.0.0) is bound to its cabinet's, so that two games have the
// same port; each named mutex is its cabinet's ("JGT-2"), for a game that runs once per PC
static int on_this_pc(void)
{
    return g_count && (g_address[g_cabinet - 1] & 0xFF) == 127;
}

static HANDLE(WINAPI *o_CreateMutexA)(LPSECURITY_ATTRIBUTES, BOOL, LPCSTR);
static HANDLE WINAPI l_CreateMutexA(LPSECURITY_ATTRIBUTES sa, BOOL owner, LPCSTR name)
{
    if (!on_this_pc() || !name || !*name)
        return o_CreateMutexA(sa, owner, name);
    char own[MAX_PATH];
    snprintf(own, sizeof own, "%s-cab%d", name, g_cabinet);
    wl_log("link: on this PC, the game's mutex \"%s\" made \"%s\"", name, own);
    return o_CreateMutexA(sa, owner, own);
}

static HANDLE(WINAPI *o_CreateMutexW)(LPSECURITY_ATTRIBUTES, BOOL, LPCWSTR);
static HANDLE WINAPI l_CreateMutexW(LPSECURITY_ATTRIBUTES sa, BOOL owner, LPCWSTR name)
{
    if (!on_this_pc() || !name || !*name)
        return o_CreateMutexW(sa, owner, name);
    wchar_t own[MAX_PATH];
    swprintf(own, MAX_PATH, L"%s-cab%d", name, g_cabinet);
    wl_log("link: on this PC, the game's mutex \"%S\" made \"%S\"", name, own);
    return o_CreateMutexW(sa, owner, own);
}

static int WSAAPI l_bind(SOCKET s, const sockaddr *a, int len)
{
    sockaddr_in mine;
    if (on_this_pc() && is_inet(a, len) && ((const sockaddr_in *)a)->sin_addr.s_addr == INADDR_ANY)
    {
        memcpy(&mine, a, sizeof mine);
        mine.sin_addr.s_addr = g_address[g_cabinet - 1];
        a = (const sockaddr *)&mine;
        len = sizeof mine;
    }
    if (g_count && g_virtualNet && is_inet(a, len) && (((const sockaddr_in *)a)->sin_addr.s_addr & 0x00FFFFFF) == g_virtualNet)
    {
        int k = virtual_cabinet(((const sockaddr_in *)a)->sin_addr.s_addr);
        static volatile LONG warned;
        if (k != g_cabinet && !InterlockedExchange(&warned, 1))
            wl_log("link: the game calls itself cabinet %d, LINK's place is %d: set its own number (its test menu) to %d", k, g_cabinet,
                   g_cabinet);
        memcpy(&mine, a, sizeof mine);
        mine.sin_addr.s_addr = g_address[g_cabinet - 1];
        a = (const sockaddr *)&mine;
        len = sizeof mine;
    }
    int r = o_bind(s, a, len);
    DWORD err = WSAGetLastError();
    if (g_count && a && a->sa_family == AF_INET6 && len >= (int)sizeof(sockaddr_in6))
    {
        static volatile LONG logged6;
        char from[300];
        if (InterlockedIncrement(&logged6) <= 20)
            wl_log("link: bind IPv6 port %u -> %d (%lu), socket %Iu [%s]", ntohs(((const sockaddr_in6 *)a)->sin6_port), r, r ? err : 0, (ULONG_PTR)s,
                   callers(WL_CALLER, from, sizeof from));
    }
    if (g_count && is_inet(a, len))
    {
        int udp = udp_socket(s), port = ntohs(((const sockaddr_in *)a)->sin_port);
        if (!r && udp)
            udp_bound(s, port);
        char t[20], from[300];
        wl_log("link: bind %s:%u -> %d (%lu), %s socket %Iu [%s]", wl_ip_text(((const sockaddr_in *)a)->sin_addr.s_addr, t, sizeof t), port, r, r ? err : 0,
               udp ? "UDP" : "TCP", (ULONG_PTR)s, callers(WL_CALLER, from, sizeof from));
    }
    WSASetLastError(err);
    return r;
}

static int(WSAAPI *o_listen)(SOCKET, int);
static int WSAAPI l_listen(SOCKET s, int backlog)
{
    int r = o_listen(s, backlog);
    DWORD err = WSAGetLastError();
    if (g_count)
    {
        sockaddr_in me = {};
        int len = sizeof me;
        wl_busy_enter();
        getsockname(s, (sockaddr *)&me, &len);
        wl_busy_leave();
        wl_log("link: listen on port %u -> %d (%lu)", ntohs(me.sin_port), r, r ? err : 0);
    }
    WSASetLastError(err);
    return r;
}

static int(WSAAPI *o_connect)(SOCKET, const sockaddr *, int);
static int WSAAPI l_connect(SOCKET s, const sockaddr *a, int len)
{
    if (!g_count || !is_inet(a, len))
        return o_connect(s, a, len);
    sockaddr_in real;
    memcpy(&real, a, sizeof real);
    if (wl_system_game_server_route(WL_CALLER, (sockaddr *)&real, sizeof real)) // its online server
        return o_connect(s, (const sockaddr *)&real, sizeof real);
    real.sin_addr.s_addr = to_real(real.sin_addr.s_addr);
    a = (const sockaddr *)&real;
    len = sizeof real;
    const sockaddr_in *to = (const sockaddr_in *)a;
    int pc = pc_of(to->sin_addr.s_addr);
    // A UDP socket's connect to port 0 sends nothing: Wangan Midnight's to 8.8.8.8:0 learns its card
    // by getsockname, which system.cpp answers (the cabinet's card's)
    if (!pc && !local(to->sin_addr.s_addr) && !to->sin_port && udp_socket(s) && wl_system_udp_probe(s, a, len))
        return 0;
    if (!pc && !local(to->sin_addr.s_addr) && wl_system_address_allowed(to->sin_addr.s_addr)) // a server the user named
        return o_connect(s, a, len);
    if (!pc && !local(to->sin_addr.s_addr))
    {
        refused("connect", to);
        WSASetLastError(WSAENETUNREACH);
        return SOCKET_ERROR;
    }
    int r = o_connect(s, a, len);
    DWORD err = WSAGetLastError();
    if (pc)
    {
        if (r == 0 || err == WSAEWOULDBLOCK)
            socket_pc(s, pc);
        static volatile LONG logged[LINK_MAX];
        char t[20];
        if (r == 0 || err == WSAEWOULDBLOCK || InterlockedIncrement(&logged[pc - 1]) <= 10)
            wl_log("link: connect cabinet %d (%s:%u) -> %d (%lu)", pc, wl_ip_text(to->sin_addr.s_addr, t, sizeof t), ntohs(to->sin_port), r, r ? err : 0);
    }
    WSASetLastError(err);
    return r;
}

static SOCKET(WSAAPI *o_accept)(SOCKET, sockaddr *, int *);
static SOCKET WSAAPI l_accept(SOCKET s, sockaddr *a, int *len)
{
    sockaddr_in from = {};
    int fromLen = sizeof from;
    SOCKET r = o_accept(s, a ? a : (sockaddr *)&from, a ? len : &fromLen);
    if (r == INVALID_SOCKET || !g_count)
        return r;
    const sockaddr_in *peer = a ? (const sockaddr_in *)a : &from;
    if ((a ? len && is_inet(a, *len) : 1) && peer->sin_family == AF_INET)
    {
        int pc = pc_of(peer->sin_addr.s_addr);
        char t[20];
        wl_log("link: accept %s:%u (%s)", wl_ip_text(peer->sin_addr.s_addr, t, sizeof t), ntohs(peer->sin_port), pc ? "a PC of LINK" : "not of LINK");
        if (pc)
            socket_pc(r, pc);
        if (a)
            to_game(a);
    }
    return r;
}

// A TCP peer's address (Wangan Midnight accepts by AcceptEx): a PC of LINK as the game knows it
static int(WSAAPI *o_getpeername)(SOCKET, sockaddr *, int *);
static int WSAAPI l_getpeername(SOCKET s, sockaddr *a, int *len)
{
    int r = o_getpeername(s, a, len);
    if (!r && g_count && len && is_inet(a, *len))
        to_game(a);
    return r;
}

static void(WINAPI *o_GetAcceptExSockaddrs)(PVOID, DWORD, DWORD, DWORD, sockaddr **, LPINT, sockaddr **, LPINT);
static void WINAPI l_GetAcceptExSockaddrs(PVOID buffer, DWORD data, DWORD localSize, DWORD remoteSize, sockaddr **local, LPINT localLen,
                                          sockaddr **remote, LPINT remoteLen)
{
    o_GetAcceptExSockaddrs(buffer, data, localSize, remoteSize, local, localLen, remote, remoteLen);
    if (!g_count || !remote || !*remote || !remoteLen || !is_inet(*remote, *remoteLen))
        return;
    const sockaddr_in *peer = (const sockaddr_in *)*remote;
    int pc = pc_of(peer->sin_addr.s_addr);
    static volatile LONG logged;
    char t[20];
    if (InterlockedIncrement(&logged) <= 30)
        wl_log("link: accepted %s:%u (AcceptEx, %s)", wl_ip_text(peer->sin_addr.s_addr, t, sizeof t), ntohs(peer->sin_port),
               pc ? "a PC of LINK" : "not of LINK");
    to_game(*remote);
}

static int(WSAAPI *o_sendto)(SOCKET, const char *, int, int, const sockaddr *, int);
static int WSAAPI l_sendto(SOCKET s, const char *buf, int n, int flags, const sockaddr *a, int len)
{
    if (!g_count || !is_inet(a, len))
        return o_sendto(s, buf, n, flags, a, len);
    sockaddr_in to;
    memcpy(&to, a, sizeof to);
    ULONG ip = to.sin_addr.s_addr = to_real(to.sin_addr.s_addr);
    a = (const sockaddr *)&to;
    len = sizeof to;
    int group = multicast(ip);
    if (broadcast(ip) || group)
    {
        // Each PC of LINK, its own too (a broadcast comes back to its sender, a multicast too
        // by default); a multicast group's datagram goes to each of them as itself
        int r = n;
        DWORD err = 0;
        int port = ntohs(to.sin_port), shared = udp_sockets(port);
        ULONG network = !group && shared > 1 ? link_broadcast() : 0;
        static volatile LONG toldGroup;
        char g[20];
        if (group && !InterlockedExchange(&toldGroup, 1))
            wl_log("link: the game's multicast to %s:%u goes to each PC of LINK", wl_ip_text(ip, g, sizeof g), port);
        if (network)
        {
            // Several of the game's sockets on that port (its own PC's, the others' the same):
            // a broadcast on LINK's network reaches each; the PCs of LINK outside it one by one
            static volatile LONG told;
            if (!InterlockedExchange(&told, 1))
                wl_log("link: %d of the game's sockets on port %u: its broadcasts to it go as a broadcast on LINK's network", shared, port);
            to.sin_addr.s_addr = network;
            int sent = o_sendto(s, buf, n, flags, (const sockaddr *)&to, sizeof to);
            if (sent < 0)
                err = WSAGetLastError();
            for (int i = 0; i < g_count; i++)
                if (g_address[i] && (g_address[i] & g_netMask) == (network & g_netMask))
                {
                    to.sin_addr.s_addr = g_address[i];
                    count(i + 1, 1, sent);
                    packet("sent (broadcast on the network) to", i + 1, &to, s, buf, sent);
                }
        }
        for (int i = 0; i < g_count; i++)
        {
            if (!g_address[i] || (network && (g_address[i] & g_netMask) == (network & g_netMask)))
                continue;
            to.sin_addr.s_addr = g_address[i];
            int sent = o_sendto(s, buf, n, flags, (const sockaddr *)&to, sizeof to);
            if (sent < 0)
                err = WSAGetLastError();
            count(i + 1, 1, sent);
            packet(group ? "sent (multicast) to" : "sent (broadcast) to", i + 1, &to, s, buf, sent);
        }
        WSASetLastError(err);
        return r;
    }
    int pc = pc_of(ip);
    if (!pc && !local(ip) && !wl_system_address_allowed(ip)) // a server the user named goes through, as connect's does
    {
        refused("sendto", &to);
        return n; // lost, as on a network
    }
    int r = o_sendto(s, buf, n, flags, a, len);
    DWORD err = WSAGetLastError();
    if (pc)
    {
        count(pc, 1, r);
        packet("sent to", pc, &to, s, buf, r);
    }
    WSASetLastError(err);
    return r;
}

static int(WSAAPI *o_recvfrom)(SOCKET, char *, int, int, sockaddr *, int *);
static int WSAAPI l_recvfrom(SOCKET s, char *buf, int n, int flags, sockaddr *from, int *fromLen)
{
    for (int tries = 0;; tries++)
    {
        sockaddr_in own = {};
        int ownLen = sizeof own;
        sockaddr *f = from ? from : (sockaddr *)&own;
        int *fl = from ? fromLen : &ownLen;
        int r = o_recvfrom(s, buf, n, flags, f, fl);
        if (r < 0 || !g_count || !fl || !is_inet(f, *fl))
            return r;
        ULONG ip = ((const sockaddr_in *)f)->sin_addr.s_addr;
        int pc = pc_of(ip);
        if (pc || local(ip) || tries >= 16 || wl_system_address_allowed(ip)) // a server the user named is heard
        {
            DWORD err = WSAGetLastError();
            if (pc)
            {
                count(pc, 0, r);
                packet("received from", pc, (const sockaddr_in *)f, s, buf, r);
                to_game(f);
            }
            WSASetLastError(err);
            return r;
        }
        // Another host of the local network: not heard
        static volatile LONG logged;
        char t[20];
        if (InterlockedIncrement(&logged) <= 20)
            wl_log("link: a datagram from %s (not a PC of LINK) not heard", wl_ip_text(ip, t, sizeof t));
    }
}

static int(WSAAPI *o_send)(SOCKET, const char *, int, int);
static int WSAAPI l_send(SOCKET s, const char *buf, int n, int flags)
{
    int r = o_send(s, buf, n, flags);
    int pc = g_count ? pc_socket(s) : 0;
    if (pc)
    {
        DWORD err = WSAGetLastError();
        if (r >= 0)
            count(pc, 1, r);
        else if (err != WSAEWOULDBLOCK)
            tcp_end(s, pc, "send failed", err);
        WSASetLastError(err);
    }
    return r;
}

static int(WSAAPI *o_recv)(SOCKET, char *, int, int);
static int WSAAPI l_recv(SOCKET s, char *buf, int n, int flags)
{
    int r = o_recv(s, buf, n, flags);
    int pc = g_count ? pc_socket(s) : 0;
    if (pc)
    {
        DWORD err = WSAGetLastError();
        if (r > 0)
            count(pc, 0, r);
        else if (!r)
            tcp_end(s, pc, "closed by the other cabinet", 0);
        else if (err != WSAEWOULDBLOCK && err != WSAETIMEDOUT)
            tcp_end(s, pc, "recv failed", err);
        WSASetLastError(err);
    }
    return r;
}

static int(WSAAPI *o_closesocket)(SOCKET);
static int WSAAPI l_closesocket(SOCKET s)
{
    if (int port = g_count ? udp_closed(s) : 0)
    {
        static volatile LONG logged;
        char from[300];
        if (InterlockedIncrement(&logged) <= 50)
            wl_log("link: closesocket of UDP socket %Iu (port %u) [%s]", (ULONG_PTR)s, port, callers(WL_CALLER, from, sizeof from));
    }
    if (int pc = g_count ? pc_socket(s) : 0)
    {
        tcp_end(s, pc, "closed by this cabinet", 0);
        for (int i = 0; i < SOCKETS; i++)
            if (g_sockets[i].pc && g_sockets[i].s == s)
                g_sockets[i].pc = 0;
    }
    return o_closesocket(s);
}

// ------------------------------------------------------------------------------
// The PC's cards: the one of LINK
// ------------------------------------------------------------------------------

static ULONG own(void)
{
    return g_count ? g_address[g_cabinet - 1] : 0;
}

int wl_link_one_pc(void)
{
    if (!g_count)
        return 0;
    for (int i = 0; i < g_count; i++)
        if ((g_address[i] & 0xFF) != 127)
            return 0;
    return 1;
}

ULONG wl_link_local(void)
{
    return wl_link_one_pc() ? own() : htonl(INADDR_LOOPBACK);
}

// The PC's own name: its LINK address alone. GRID advertises the first address of
// gethostbyname(gethostname()) that is not 127.0.0.1, Wasteland Racers takes the first as its
// cabinet's identity (the lowest hosts): a VPN's or a virtual card's would be given otherwise.
// Other names (the game's servers) go through
static hostent *(WSAAPI *o_gethostbyname)(const char *);
static hostent *WSAAPI l_gethostbyname(const char *name)
{
    char me[256] = "";
    wl_busy_enter();
    int mine = g_count && name && !gethostname(me, sizeof me) && (!_stricmp(name, me) || !name[0]);
    wl_busy_leave();
    if (!mine)
        return o_gethostbyname(name);
    static ULONG address;
    static char *list[2] = {(char *)&address, NULL};
    static char *aliases[1] = {NULL};
    static char hostName[256];
    static hostent h;
    address = g_nameVirtual && g_virtualNet ? g_virtualNet | (ULONG)(g_virtualFirst + g_cabinet - 1) << 24 : own();
    snprintf(hostName, sizeof hostName, "%s", me);
    h.h_name = hostName;
    h.h_aliases = aliases;
    h.h_addrtype = AF_INET;
    h.h_length = 4;
    h.h_addr_list = list;
    static volatile LONG logged;
    char t[20];
    if (InterlockedIncrement(&logged) <= 3)
        wl_log("link: gethostbyname(\"%s\"), this PC: %s alone", name, wl_ip_text(address, t, sizeof t));
    return &h;
}

void wl_link_virtual_name(void)
{
    g_nameVirtual = 1;
}

void wl_link_name_is_address(void)
{
    g_nameIsAddress = 1;
    char t[20];
    if (g_count)
        wl_log("link: the PC's name, for the game, is its address of LINK (%s)", wl_ip_text(own(), t, sizeof t));
}

static int(WSAAPI *o_gethostname)(char *, int);
static int WSAAPI l_gethostname(char *name, int size)
{
    if (!g_count || !g_nameIsAddress || !name)
        return o_gethostname(name, size);
    char t[20];
    wl_ip_text(own(), t, sizeof t);
    if (size <= (int)strlen(t))
    {
        WSASetLastError(WSAEFAULT);
        return SOCKET_ERROR;
    }
    memcpy(name, t, strlen(t) + 1);
    static volatile LONG logged;
    if (InterlockedIncrement(&logged) <= 3)
        wl_log("link: gethostname -> \"%s\"", name);
    return 0;
}

static int(WSAAPI *o_WSAIoctl)(SOCKET, DWORD, LPVOID, DWORD, LPVOID, DWORD, LPDWORD, LPWSAOVERLAPPED, LPWSAOVERLAPPED_COMPLETION_ROUTINE);
static int WSAAPI l_WSAIoctl(SOCKET s, DWORD code, LPVOID in, DWORD inSize, LPVOID out, DWORD outSize, LPDWORD returned, LPWSAOVERLAPPED ov,
                             LPWSAOVERLAPPED_COMPLETION_ROUTINE done)
{
    int r = o_WSAIoctl(s, code, in, inSize, out, outSize, returned, ov, done);
    if (r || code != SIO_GET_INTERFACE_LIST || !g_count || !out || !returned)
        return r;
    INTERFACE_INFO *list = (INTERFACE_INFO *)out;
    int n = (int)(*returned / sizeof(INTERFACE_INFO)), kept = 0, ours = 0;
    for (int i = 0; i < n; i++)
    {
        ULONG ip = list[i].iiAddress.AddressIn.sin_addr.s_addr;
        ours |= ip == own();
        if (ip == own() || local(ip))
            list[kept++] = list[i];
    }
    if (!ours)
        return r; // its card not found: left as Windows gives it
    *returned = kept * sizeof(INTERFACE_INFO);
    static volatile LONG logged;
    if (InterlockedIncrement(&logged) <= 3)
        wl_log("link: the PC's cards (SIO_GET_INTERFACE_LIST): %d of %d shown, this PC's of LINK and the loopback", kept, n);
    return r;
}

static DWORD(WINAPI *o_GetAdaptersInfo)(PIP_ADAPTER_INFO, PULONG);
static DWORD WINAPI l_GetAdaptersInfo(PIP_ADAPTER_INFO info, PULONG size)
{
    DWORD r = o_GetAdaptersInfo(info, size);
    if (r != NO_ERROR || !g_count || !info)
        return r;
    char t[20];
    wl_ip_text(own(), t, sizeof t);
    PIP_ADAPTER_INFO mine = NULL;
    int n = 0;
    for (PIP_ADAPTER_INFO a = info; a; a = a->Next, n++)
        for (PIP_ADDR_STRING ip = &a->IpAddressList; ip && !mine; ip = ip->Next)
            if (!strcmp(ip->IpAddress.String, t))
                mine = a;
    if (!mine && on_this_pc() && info->AddressLength >= 6)
    {
        // A link on this PC: no card has the cabinet's address (127.x); the first one shown with it,
        // its MAC address the cabinet's own (its last byte changed), as two cabinets' would be
        strcpy_s(info->IpAddressList.IpAddress.String, sizeof info->IpAddressList.IpAddress.String, t);
        strcpy_s(info->IpAddressList.IpMask.String, sizeof info->IpAddressList.IpMask.String, "255.0.0.0");
        info->IpAddressList.Next = NULL;
        info->Address[5] = (BYTE)(info->Address[5] ^ g_cabinet);
        info->Next = NULL;
        static volatile LONG said;
        if (InterlockedIncrement(&said) <= 3)
            wl_log("link: on this PC, the PC's cards (GetAdaptersInfo): one shown, with %s and its MAC's last byte %02x", t, info->Address[5]);
        return r;
    }
    if (!mine)
        return r;
    if (mine != info)
        memcpy(info, mine, sizeof *info);
    info->Next = NULL;
    static volatile LONG logged;
    if (InterlockedIncrement(&logged) <= 3)
        wl_log("link: the PC's cards (GetAdaptersInfo): the one of %s shown, %d left out", t, n - 1);
    return r;
}

static ULONG(WINAPI *o_GetAdaptersAddresses)(ULONG, ULONG, PVOID, PIP_ADAPTER_ADDRESSES, PULONG);
static ULONG WINAPI l_GetAdaptersAddresses(ULONG family, ULONG flags, PVOID reserved, PIP_ADAPTER_ADDRESSES list, PULONG size)
{
    ULONG r = o_GetAdaptersAddresses(family, flags, reserved, list, size);
    if (r != NO_ERROR || !g_count || !list)
        return r;
    PIP_ADAPTER_ADDRESSES mine = NULL, loop = NULL;
    int n = 0;
    for (PIP_ADAPTER_ADDRESSES a = list; a; a = a->Next, n++)
    {
        if (a->IfType == IF_TYPE_SOFTWARE_LOOPBACK && !loop)
            loop = a;
        for (PIP_ADAPTER_UNICAST_ADDRESS u = a->FirstUnicastAddress; u && !mine; u = u->Next)
            if (u->Address.lpSockaddr && u->Address.lpSockaddr->sa_family == AF_INET &&
                ((const sockaddr_in *)u->Address.lpSockaddr)->sin_addr.s_addr == own())
                mine = a;
    }
    if (!mine)
        return r;
    if (mine != list)
    {
        // The first entry made this PC's card (the list's start is the caller's)
        IP_ADAPTER_ADDRESSES copy = *mine;
        *list = copy;
    }
    list->Next = loop && loop != mine && loop != list ? loop : NULL;
    if (list->Next)
        list->Next->Next = NULL;
    static volatile LONG logged;
    char t[20];
    if (InterlockedIncrement(&logged) <= 3)
        wl_log("link: the PC's cards (GetAdaptersAddresses): the one of %s shown%s, of %d", wl_ip_text(own(), t, sizeof t), list->Next ? " and the loopback" : "", n);
    return r;
}

// ------------------------------------------------------------------------------

static int patch(HMODULE exe, const char *dll, int ordinal, const char *name, void *fn, void **original)
{
    return (ordinal && wl_patch_iat(exe, dll, (const char *)(ULONG_PTR)ordinal, fn, original)) || wl_patch_iat(exe, dll, name, fn, original);
}

// dpnet.dll finds iphlpapi's functions by name
static FARPROC(WINAPI *o_dpnetGetProcAddress)(HMODULE, LPCSTR);
static FARPROC WINAPI l_dpnetGetProcAddress(HMODULE mod, LPCSTR name)
{
    FARPROC f = o_dpnetGetProcAddress(mod, name);
    if (!f || !g_count || (ULONG_PTR)name < 0x10000)
        return f;
    if (!strcmp(name, "GetAdaptersAddresses"))
    {
        if (!o_GetAdaptersAddresses)
            o_GetAdaptersAddresses = (ULONG(WINAPI *)(ULONG, ULONG, PVOID, PIP_ADAPTER_ADDRESSES, PULONG))f;
        return (FARPROC)l_GetAdaptersAddresses;
    }
    if (!strcmp(name, "GetAdaptersInfo"))
    {
        if (!o_GetAdaptersInfo)
            o_GetAdaptersInfo = (DWORD(WINAPI *)(PIP_ADAPTER_INFO, PULONG))f;
        return (FARPROC)l_GetAdaptersInfo;
    }
    return f;
}

// Its datagrams, sent overlapped (once each, as they are): the first ones with each PC and its
// broadcasts logged
static int(WSAAPI *o_WSASendTo)(SOCKET, LPWSABUF, DWORD, LPDWORD, DWORD, const sockaddr *, int, LPWSAOVERLAPPED, LPWSAOVERLAPPED_COMPLETION_ROUTINE);
static int WSAAPI l_WSASendTo(SOCKET s, LPWSABUF bufs, DWORD n, LPDWORD sent, DWORD flags, const sockaddr *to, int toLen, LPWSAOVERLAPPED ov,
                              LPWSAOVERLAPPED_COMPLETION_ROUTINE done)
{
    int r = o_WSASendTo(s, bufs, n, sent, flags, to, toLen, ov, done);
    if (!g_count || !to || !bufs || !n)
        return r;
    DWORD err = WSAGetLastError();
    sockaddr_in mapped = {};
    if (to->sa_family == AF_INET6 && toLen >= (int)sizeof(sockaddr_in6))
    {
        // IPv6 (a dual socket's): ::ffff:a.b.c.d is IPv4's a.b.c.d
        const sockaddr_in6 *in6 = (const sockaddr_in6 *)to;
        if (!IN6_IS_ADDR_V4MAPPED(&in6->sin6_addr))
        {
            static volatile LONG logged6;
            if (InterlockedIncrement(&logged6) <= 10)
                wl_log("link: DirectPlay sent to an IPv6 address, port %u: %lu bytes -> %d (%lu)", ntohs(in6->sin6_port), bufs[0].len, r, r ? err : 0);
            WSASetLastError(err);
            return r;
        }
        mapped.sin_family = AF_INET;
        mapped.sin_port = in6->sin6_port;
        memcpy(&mapped.sin_addr, &in6->sin6_addr.s6_addr[12], 4);
        to = (const sockaddr *)&mapped;
        toLen = sizeof mapped;
    }
    if (!is_inet(to, toLen))
    {
        WSASetLastError(err);
        return r;
    }
    const sockaddr_in *in = (const sockaddr_in *)to;
    int pc = pc_of(in->sin_addr.s_addr);
    if (pc)
    {
        count(pc, 1, (int)bufs[0].len);
        packet("DirectPlay sent to", pc, in, s, bufs[0].buf, (int)bufs[0].len);
    }
    else
    {
        static volatile LONG logged;
        char t[20];
        if (InterlockedIncrement(&logged) <= 30)
            wl_log("link: DirectPlay sent to %s:%u (%s): %lu bytes -> %d (%lu)", wl_ip_text(in->sin_addr.s_addr, t, sizeof t), ntohs(in->sin_port),
                   broadcast(in->sin_addr.s_addr) ? "a broadcast" : local(in->sin_addr.s_addr) ? "this PC" : "not a PC of LINK", bufs[0].len, r,
                   r ? err : 0);
    }
    WSASetLastError(err);
    return r;
}

// An import of a system DLL's, by name or by number: the entry holding that function
static int patch_system(HMODULE mod, const char *dll, const char *name, void *fn, void **original)
{
    HMODULE from = GetModuleHandleA(dll);
    ULONG_PTR real = from ? (ULONG_PTR)GetProcAddress(from, name) : 0;
    BYTE *base = (BYTE *)mod;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    IMAGE_DATA_DIRECTORY dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!real || !dir.VirtualAddress)
        return 0;
    for (IMAGE_IMPORT_DESCRIPTOR *d = (IMAGE_IMPORT_DESCRIPTOR *)(base + dir.VirtualAddress); d->Name; d++)
    {
        if (_stricmp((const char *)(base + d->Name), dll))
            continue;
        for (IMAGE_THUNK_DATA *iat = (IMAGE_THUNK_DATA *)(base + d->FirstThunk); iat->u1.Function; iat++)
            if (iat->u1.Function == real)
            {
                DWORD old;
                VirtualProtect(&iat->u1.Function, sizeof iat->u1.Function, PAGE_READWRITE, &old);
                if (original && !*original)
                    *original = (void *)iat->u1.Function;
                iat->u1.Function = (ULONG_PTR)fn;
                VirtualProtect(&iat->u1.Function, sizeof iat->u1.Function, old, &old);
                return 1;
            }
    }
    return 0;
}

void wl_link_dpnet(void)
{
    static volatile LONG done;
    HMODULE dpnet = g_count ? GetModuleHandleW(L"dpnet.dll") : NULL;
    if (!dpnet || InterlockedExchange(&done, 1))
        return;
    // Its imports of WS2_32 are by number
    static const struct
    {
        const char *dll, *name;
        void *fn, **original;
    } table[] = {
        {"WS2_32.dll", "gethostbyname", (void *)l_gethostbyname, (void **)&o_gethostbyname},
        {"WS2_32.dll", "bind", (void *)l_bind, (void **)&o_bind},
        {"WS2_32.dll", "WSASendTo", (void *)l_WSASendTo, (void **)&o_WSASendTo},
        {"WS2_32.dll", "closesocket", (void *)l_closesocket, (void **)&o_closesocket},
        {"KERNEL32.dll", "GetProcAddress", (void *)l_dpnetGetProcAddress, (void **)&o_dpnetGetProcAddress},
    };
    char found[160] = "";
    int at = 0;
    for (size_t i = 0; i < sizeof table / sizeof table[0]; i++)
        if (patch_system(dpnet, table[i].dll, table[i].name, table[i].fn, table[i].original))
            at += snprintf(found + at, sizeof found - at, "%s%s", at ? " " : "", table[i].name);
    wl_log("link: Windows' DirectPlay (dpnet.dll) loaded, its functions taken: %s", found[0] ? found : "none");
}

static void link_patch(HMODULE exe)
{
    static const struct
    {
        const char *dll;
        int ordinal;
        const char *name;
        void *fn, **original;
    } table[] = {
        {"WS2_32.dll", 2, "bind", (void *)l_bind, (void **)&o_bind},
        {"WS2_32.dll", 13, "listen", (void *)l_listen, (void **)&o_listen},
        {"WS2_32.dll", 4, "connect", (void *)l_connect, (void **)&o_connect},
        {"WS2_32.dll", 1, "accept", (void *)l_accept, (void **)&o_accept},
        {"WS2_32.dll", 20, "sendto", (void *)l_sendto, (void **)&o_sendto},
        {"WS2_32.dll", 17, "recvfrom", (void *)l_recvfrom, (void **)&o_recvfrom},
        {"WS2_32.dll", 19, "send", (void *)l_send, (void **)&o_send},
        {"WS2_32.dll", 16, "recv", (void *)l_recv, (void **)&o_recv},
        {"WS2_32.dll", 3, "closesocket", (void *)l_closesocket, (void **)&o_closesocket},
        {"WS2_32.dll", 0, "WSAIoctl", (void *)l_WSAIoctl, (void **)&o_WSAIoctl},
        {"WS2_32.dll", 52, "gethostbyname", (void *)l_gethostbyname, (void **)&o_gethostbyname},
        {"WS2_32.dll", 57, "gethostname", (void *)l_gethostname, (void **)&o_gethostname},
        {"WS2_32.dll", 5, "getpeername", (void *)l_getpeername, (void **)&o_getpeername},
        {"MSWSOCK.dll", 0, "GetAcceptExSockaddrs", (void *)l_GetAcceptExSockaddrs, (void **)&o_GetAcceptExSockaddrs},
        // Winsock 1's (Sega Rally 3, by number): the same functions, the same numbers
        {"WSOCK32.dll", 2, "bind", (void *)l_bind, (void **)&o_bind},
        {"WSOCK32.dll", 13, "listen", (void *)l_listen, (void **)&o_listen},
        {"WSOCK32.dll", 4, "connect", (void *)l_connect, (void **)&o_connect},
        {"WSOCK32.dll", 1, "accept", (void *)l_accept, (void **)&o_accept},
        {"WSOCK32.dll", 20, "sendto", (void *)l_sendto, (void **)&o_sendto},
        {"WSOCK32.dll", 17, "recvfrom", (void *)l_recvfrom, (void **)&o_recvfrom},
        {"WSOCK32.dll", 19, "send", (void *)l_send, (void **)&o_send},
        {"WSOCK32.dll", 16, "recv", (void *)l_recv, (void **)&o_recv},
        {"WSOCK32.dll", 3, "closesocket", (void *)l_closesocket, (void **)&o_closesocket},
        {"WSOCK32.dll", 52, "gethostbyname", (void *)l_gethostbyname, (void **)&o_gethostbyname},
        {"WSOCK32.dll", 57, "gethostname", (void *)l_gethostname, (void **)&o_gethostname},
        {"IPHLPAPI.DLL", 0, "GetAdaptersInfo", (void *)l_GetAdaptersInfo, (void **)&o_GetAdaptersInfo},
        {"IPHLPAPI.DLL", 0, "GetAdaptersAddresses", (void *)l_GetAdaptersAddresses, (void **)&o_GetAdaptersAddresses},
        {"KERNEL32.dll", 0, "CreateMutexA", (void *)l_CreateMutexA, (void **)&o_CreateMutexA},
        {"KERNEL32.dll", 0, "CreateMutexW", (void *)l_CreateMutexW, (void **)&o_CreateMutexW},
    };
    char found[320] = "";
    int at = 0;
    for (size_t i = 0; i < sizeof table / sizeof table[0]; i++)
        if (patch(exe, table[i].dll, table[i].ordinal, table[i].name, table[i].fn, table[i].original))
            at += snprintf(found + at, sizeof found - at, "%s%s", at ? " " : "", table[i].name);
    wl_log("link: the game's network functions taken: %s", found[0] ? found : "none");
}

void wl_link_module(HMODULE mod)
{
    if (!g_count || !mod)
        return;
    char path[MAX_PATH] = "";
    GetModuleFileNameA(mod, path, sizeof path);
    const char *base = strrchr(path, '\\');
    wl_log("link: %s, the game's network module:", base ? base + 1 : path);
    link_patch(mod);
}
