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

#include <winsock2.h>
#include <windows.h>
#include <stdio.h>
#include <string.h>

#include "hooks.h"
#include "link.h"
#include "log.h"
#include "pcp.h"

struct Server
{
    unsigned short port;
    const char *name;
    WlPcpHandler handler;
    char last[256];
    volatile LONG connects;
};

static Server g_servers[8];
static int g_serverCount;

const char *wl_pcp_value(const char *request, const char *keyword, char *value, size_t size)
{
    size_t n = strlen(keyword);
    value[0] = 0;
    for (const char *p = request; p && *p;)
    {
        if (!strncmp(p, keyword, n) && (p[n] == '=' || p[n] == '&' || !p[n]))
        {
            const char *v = p[n] == '=' ? p + n + 1 : p + n;
            size_t len = strcspn(v, "&");
            if (len >= size)
                len = size - 1;
            memcpy(value, v, len);
            value[len] = 0;
            return value;
        }
        p = strchr(p, '&');
        if (p)
            p++;
    }
    return value;
}

// Initial D 8's billing update dials the port named in the text answer and writes
// the signature there. send() is done only when its remaining count hits 0; then
// the client select()s and reads up to 8 bytes, succeeding if one of them is '$'.
// Keep reading so a longer write is not stalled, and leave the socket up until
// the client closes.
static void billing_data(Server *srv, SOCKET s)
{
    char buf[1024];
    int got = 0;
    DWORD start = GetTickCount();
    while (got < (int)sizeof buf && GetTickCount() - start < 1500)
    {
        u_long waiting = 0;
        ioctlsocket(s, FIONREAD, &waiting);
        if (!waiting)
        {
            if (got && GetTickCount() - start > 50)
                break;
            Sleep(5);
            continue;
        }
        int n = recv(s, buf + got, (int)sizeof buf - got, 0);
        if (n <= 0)
            break;
        got += n;
        start = GetTickCount();
    }
    wl_log("pcp %s: billing data %d bytes", srv->name, got);
    // The ack is not read here. Hold the socket so the client's send can finish.
    Sleep(500);
}

static void session(Server *srv, SOCKET s)
{
    char line[4096], response[4096];
    int used = 0;
    for (;;)
    {
        send(s, ">", 1, 0);
        // One request line
        int end = -1;
        while (end < 0)
        {
            for (int i = 0; i < used; i++)
                if (line[i] == '\n')
                {
                    end = i;
                    break;
                }
            if (end >= 0)
                break;
            if (used >= (int)sizeof line - 1)
                used = 0; // too long: dropped
            int got = recv(s, line + used, (int)sizeof line - 1 - used, 0);
            if (got <= 0)
            {
                if (used)
                    wl_log_hex("pcp: closed by the game, left unanswered:", line, used);
                return;
            }
            used += got;
        }
        int len = end;
        if (len > 0 && line[len - 1] == '\r')
            len--;
        char request[4096];
        memcpy(request, line, len);
        request[len] = 0;
        memmove(line, line + end + 1, used - end - 1);
        used -= end + 1;

        response[0] = 0;
        int keep = srv->handler(request, response, sizeof response - 2);
        // A request asked again and again (the game polls some) is logged once
        if (strcmp(request, srv->last))
            wl_log("pcp %s: \"%s\" -> \"%s\"", srv->name, request, response);
        snprintf(srv->last, sizeof srv->last, "%s", request);
        int billing = strstr(response, "port=") != NULL;
        strcat(response, "\r\n");
        send(s, response, (int)strlen(response), 0);
        // The signature goes to the port named above. The transfer on this socket
        // completes when it sees '$'. The following nearfull read is a separate
        // command and must still get the 8 hex digits.
        if (billing)
        {
            Sleep(80);
            char ack[8];
            memset(ack, '$', sizeof ack);
            int n = send(s, ack, sizeof ack, 0);
            wl_log("pcp %s: billing ack %d", srv->name, n);
        }
        if (!keep)
            return;
    }
}

static DWORD WINAPI server_thread(LPVOID arg)
{
    Server *srv = (Server *)arg;
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa))
        return 0;
    wl_busy_enter(); // the server's own sockets are not the game's
    SOCKET l = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    BOOL exclusive = TRUE;
    setsockopt(l, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char *)&exclusive, sizeof exclusive);
    sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(srv->port);
    a.sin_addr.s_addr = wl_link_local(); // 127.0.0.1; on one PC of several cabinets, its own (127.0.0.<k>)
    const unsigned char *ip = (const unsigned char *)&a.sin_addr;
    if (l == INVALID_SOCKET || bind(l, (const sockaddr *)&a, sizeof a) || listen(l, 4))
    {
        wl_log("pcp %s: cannot listen on %u.%u.%u.%u:%u (error %d)", srv->name, ip[0], ip[1], ip[2], ip[3], srv->port, WSAGetLastError());
        return 0;
    }
    wl_log("pcp %s: listening on %u.%u.%u.%u:%u", srv->name, ip[0], ip[1], ip[2], ip[3], srv->port);
    for (;;)
    {
        SOCKET s = accept(l, NULL, NULL);
        if (s == INVALID_SOCKET)
        {
            Sleep(100);
            continue;
        }
        // gcatcher (40110) reconnects ~15 Hz with empty probes — log the first few only.
        LONG n = InterlockedIncrement(&srv->connects);
        if (n <= 8 || (n <= 64 && (n & 7) == 0) || (n & 127) == 0)
            wl_log("pcp %s: the game is connected (#%d)", srv->name, (int)n);
        if (srv->port == 40108)
            billing_data(srv, s);
        else
            session(srv, s);
        closesocket(s);
        if (n <= 8 || (n <= 64 && (n & 7) == 0) || (n & 127) == 0)
            wl_log("pcp %s: closed (#%d)", srv->name, (int)n);
    }
}

void wl_pcp_serve(unsigned short port, const char *name, WlPcpHandler handler)
{
    if (g_serverCount >= (int)(sizeof g_servers / sizeof g_servers[0]))
        return;
    Server *srv = &g_servers[g_serverCount++];
    srv->port = port;
    srv->name = name;
    srv->handler = handler;
    CloseHandle(CreateThread(NULL, 0, server_thread, srv, 0, NULL));
}
