// windowsloader - runs Windows arcade games with emulated cabinet hardware
// Copyright (C) 2026 Benjamin Maurin - njz3
// License: GNU General Public License version 3 (GPL v3)
//
// This program is free software: you can redistribute it and/or modify it under the terms of
// the GNU General Public License version 3 as published by the Free Software Foundation.
// It is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even
// the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the LICENSE
// file for the full text. The author reserves the right to change the license of this code.

// The link between cabinets of a game whose cabinets find each other on their own network, by a
// broadcast, then talk to each other's addresses (Ford Racing, GTI Club, DiRT Showdown): the PCs
// of [Game.<name>] LINK are its network (link.cpp). Without LINK the game stays alone, off the
// local network (system.cpp).

#pragma once

#include <winsock2.h>
#include <windows.h>

// [Game.<name>] LINK and CABINET read (from the module's settings callback), and linked, the game's
// sockets made the link's (its import table's: ws2_32 by number or by name, iphlpapi); alone, they
// stay system.cpp's (off the local network). Returns the cabinets' count, 0 alone
int wl_link_settings(HMODULE exe);
// [Game.<name>] LINK and CABINET read for a game whose sockets must stay system.cpp's (Initial D
// 6, 7 and 8: the shop's server box found by a broadcast on TITLE_HOST, its servers' ports mapped):
// cabinet k is net.(first + k - 1) as with wl_link_virtual_net_from, what the game hears from LINK's
// PCs comes from those addresses, and system.cpp lets the game's datagrams reach LINK's PCs (a
// broadcast to each of them besides the shop's server: wl_system_lan_peers). Returns the cabinets'
// count, 0 alone (the game then stays off the local network, as before)
int wl_link_settings_peers(HMODULE exe, const char *net, int first);
// system.cpp's datagram to LINK's PC pc, counted and logged as the link's own
void wl_link_peer_sent(int pc, const sockaddr_in *to, SOCKET s, const char *data, int n);
// LINK = AUTO for a game whose own module makes its sockets the link's (Mario Kart DX): the
// cabinets found and this one's number (wl_link_cabinet, wl_link_count, wl_link_ip), the game's
// sockets left as they are. Returns the cabinets' count (AUTO's maximum), 0 alone
int wl_link_auto_only(void);
// LINK and CABINET read (fixed addresses, not AUTO's search), nothing of the network taken: this
// cabinet's number, 0 alone (a process that only needs it: amdaemon)
int wl_link_number(void);
// LINK's PC k (1..), network order; 0 when there is none (AUTO: not started yet)
ULONG wl_link_ip(int k);
// A game that gives its cabinets addresses of its own, net.k for cabinet k (Sonic & Sega All-Stars
// Racing: 192.168.88.<its CABINET ID>): net.k is LINK's PC k, net.255 a broadcast to each of them;
// its bind on net.k is on this PC's address of LINK, what it hears from PC k comes from net.k.
// The game's own number (its test menu's) must then be its place in LINK. net: "192.168.88"
void wl_link_virtual_net(const char *net);
// The same with cabinet k at net.(first + k - 1) (K.O. Drive: its group's first host)
void wl_link_virtual_net_from(const char *net, int first);
// With wl_link_virtual_net: the PC's own name resolves to the cabinet's address of the game's
// network, not its PC's (H2Overdrive: its player is the last byte of its own address)
void wl_link_virtual_name(void);
// A game that tells the others its PC's name to connect to (Wasteland Racers: its DirectPlay host,
// which Windows' dpnet.dll resolves itself, a VPN's address possibly first): its gethostname gives
// its address of LINK ("192.168.1.4")
void wl_link_name_is_address(void);
// Windows' DirectPlay (dpnet.dll, loaded by the game's CoCreateInstance: D1GP, Wasteland Racers,
// Wacky Races, Valve Limit R) linked: it finds the PC's cards (GetAdaptersAddresses,
// GetAdaptersInfo, gethostbyname of its name) as the game does, the card of LINK alone, so it
// listens there and not on a VPN's. Called after each CoCreateInstance (system.cpp), once
void wl_link_dpnet(void);
// Linked, a DLL of the game's that has sockets of its own (Crazy Ride's Plugins\McastUDP.dll,
// loaded after the settings): its import table's functions made the link's too
void wl_link_module(HMODULE mod);
// This cabinet's number, 1.. (CABINET, or its PC's place in LINK); 1 alone
int wl_link_cabinet(void);
int wl_link_count(void);
// LINK's PC k (1..) as text ("192.168.1.4"); 0 when there is none
int wl_link_address(int k, char *buf, size_t size);
// For a game's sockets that the link's functions do not see (Wangan Midnight's overlapped
// WSASendTo and WSARecvFrom, through a completion port), addresses in network order: the PC of
// LINK an address is (1.., 0 for none); the game's address of a cabinet (wl_link_virtual_net) made
// its PC's, and a PC's made the game's; a datagram with PC pc counted and logged as the link's own
// ("sent to", "received from")
int wl_link_pc_of(ULONG ip);
// The shop's server reached at an address of LINK (its PC is a cabinet's): its port remembered, what
// comes from there stays the server's (recvfrom, getpeername)
void wl_link_server_used(const sockaddr *a, int len);
// Several cabinets on one PC (a test: LINK = 127.0.0.1,127.0.0.2, each game its CABINET): 1 when every
// PC of LINK is on the loopback. Then each cabinet's own servers (pcp, ALL.Net's) and the game's
// sockets are on its own address of LINK (127.0.0.<k>), wl_link_local, not 127.0.0.1 for all
int wl_link_one_pc(void);
// This cabinet's loopback address, network order: 127.0.0.1, or its LINK address on one PC
ULONG wl_link_local(void);
ULONG wl_link_to_real(ULONG ip);
void wl_link_to_game(sockaddr_in *a);
void wl_link_traffic(const char *what, int pc, const sockaddr_in *peer, SOCKET s, const char *data, int n);
