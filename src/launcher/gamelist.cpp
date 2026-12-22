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

// The picker's table of the games windowsloader plays (gamelist.h). The entries with the most
// conditions come first: the first one that fits is the game.

#include "gamelist.h"
#include "lang.h"
#include "filecrc.h"

#include <stdio.h>
#include <string.h>
#include <wchar.h>

const WlKnownGame g_wlKnownGames[] = {
    {"Sega Rally 3", "segarally3", "", {L"Rally.exe"}, {0x9228B72E}, {NULL}, 0, NULL, "Sega Europa-R", "2008", WL_GAME_PLAYS,
     WL_N("Carte d'E/S USB émulée ; force du volant calculée par le jeu."), WL_FEATURE_YES, WL_FEATURE_YES},
    {"Daytona Championship USA", "daytona3", "171221", {L"Daytona.exe"}, {0x08823BEF}, {NULL}, 0, NULL, "Sega (PC)", "2017", WL_GAME_PLAYS,
     WL_N("Carte d'E/S DirectInput « SEGA IO Controller », Shell de Sega (crédits) ; carte moteur de la borne, simulée, ou force calculée par le jeu (option FFB)."),
     WL_FEATURE_PARTLY, WL_FEATURE_YES},
    // The New Season Edition (2019): its own program, the same name. Told apart by the DLL from its
    // Install.ini; here the line above comes first and the picker shows both editions as it
    {"Daytona Championship USA New Season Edition", "daytona3nse", "190306", {L"Daytona.exe"}, {0x9650CBB4}, {NULL}, 0, NULL, "Sega (PC)",
     "2019", WL_GAME_PLAYS, WL_N("Carte d'E/S DirectInput « SEGA IO Controller », Shell de Sega (crédits) ; carte moteur de la borne, simulée, ou force calculée par le jeu (option FFB)."),
     WL_FEATURE_PARTLY, WL_FEATURE_YES},
    {"Ford Racing Full Blown", "fordracing", "", {L"fordracing.exe"}, {0xEB788677}, {NULL}, 0, NULL, "Sega (PC)", "2006", WL_GAME_PLAYS,
     WL_N("Carte d'E/S USB (Happ UGCI) ; moteur par le port parallèle."), WL_FEATURE_YES, WL_FEATURE_YES},
    {"Initial D Arcade Stage 6 AA", "initiald6", "", {L"id6_dump_.exe", L"InitialD6_GLW_RE_SBUU.exe"}, {0x0C422DA1, 0xBF55277C}, {NULL}, 0, NULL, "Sega RingEdge", "2011",
     WL_GAME_PLAYS, WL_N("Carte JVS, clé de la borne, carte de pilotage sur COM1. Menu de service : le jeu avec -t."),
     WL_FEATURE_PARTLY, WL_FEATURE_PARTLY},
    {"Initial D Arcade Stage 7 AAX", "initiald7", "", {L"InitialD7_GLW_RE_SBYD_dumped_.exe", L"InitialD7_GLW_RE_SBYD.exe"}, {0x2B7DF1BC, 0x9C7449DD}, {L"SBYD_Table.dat"}, 0, NULL,
     "Sega RingEdge", "2012", WL_GAME_PLAYS, WL_N("Carte JVS (pilote mxjvs), carte de pilotage ; lecteur de cartes derrière picodaemon.exe."),
     WL_FEATURE_PARTLY, WL_FEATURE_PARTLY},
    {"Initial D Arcade Stage 8 Infinity", "initiald8", "", {L"InitialD8_GLW_RE_SBZZ_redumped_.exe", L"InitialD8_GLW_RE_SBZZ_redumped4k_.exe"}, {0x56544E57, 0x8C985DE5},
     {L"SBZZ_Table.dat"}, 0, NULL, "Sega RingEdge", "2014", WL_GAME_PLAYS,
     WL_N("Carte JVS (pilote mxjvs), carte de pilotage ; lecteur de cartes derrière picodaemon.exe."), WL_FEATURE_PARTLY, WL_FEATURE_PARTLY},
    {"GRID", "grid", "1.1", {L"GRID.exe"}, {0x264E2CCF}, {NULL}, 0, NULL, "Sega Europa-R", "2008", WL_GAME_PLAYS,
     WL_N("Carte d'E/S DirectInput « SEGA IO Controller » ; force du volant calculée par le jeu."), WL_FEATURE_PARTLY, WL_FEATURE_YES},
    {"DiRT Showdown", "showdown", "1.2", {L"Showdown.exe"}, {0x879BB2CD}, {NULL}, 0, NULL, "Sega Amusements (PC)", "2015", WL_GAME_PLAYS,
     WL_N("Carte d'E/S DirectInput « SEGA IO Controller » ; moteur par le port parallèle."), WL_FEATURE_YES, WL_FEATURE_YES},
    {"K.O. Drive", "kodrive", "", {L"M-DriveR_RingWide.exe", L"M-DriveR_RingWide 1080P.exe", L"M-DriveR_RingWide original.exe"}, {0x0C2B0515, 0x9B1CC57C, 0x0C2B0515}, {NULL}, 0, NULL,
     "Sega RingWide", "2013", WL_GAME_PLAYS, WL_N("Carte JVS (pilote mxjvs), carte de pilotage. Menu de service : TestMode.exe."),
     WL_FEATURE_PARTLY, WL_FEATURE_YES},
    {"Sonic & Sega All-Stars Racing", "ssasr", "", {L"game.exe"}, {0xCEDBD852}, {L"SBVH_Table.dat"}, 0, NULL, "Sega RingWide", "2011", WL_GAME_PLAYS,
     WL_N("Carte JVS (pilote mxjvs), carte de pilotage. Menu de service : gametest.exe."), WL_FEATURE_PARTLY, WL_FEATURE_YES},
    {"Sega Racing Classic", "src", "", {L"d1a.exe"}, {0xFC87F309}, {L"rom\\SBTN_Table.dat"}, 0, NULL, "Sega RingEdge", "2009", WL_GAME_PLAYS,
     WL_N("Carte JVS, levier en H ; la carte moteur de la borne, simulée."), WL_FEATURE_YES, WL_FEATURE_YES},
    {"Let's Go Safari", "lgs", "", {L"GameSampR_RingWide.exe"}, {0x02E0DDB6}, {NULL}, 0, NULL, "Sega RingWide", "2014", WL_GAME_PLAYS,
     WL_N("Carte JVS 837-14895 ; la vibration jouée en secousse. Menu de service : GameTestR_RingWide.exe."), WL_FEATURE_PARTLY, WL_FEATURE_NO},
    {"Battle Gear 4 Tuned", "bg4", "2.8", {L"game.exe", L"game4.exe"}, {0xD379A14B, 0x041ABD56}, {L"game.inf", L"data\\drivedata"}, 0x4675EF6F, L"_MTS_FULL_SCREEN_", "Taito Type X+",
     "2007", WL_GAME_PLAYS, WL_N("Carte JVS, volant Taito sur COM1. Borne Pro : [Game.bg4] CABINET = PRO."), WL_FEATURE_PARTLY, WL_FEATURE_YES},
    {"Battle Gear 4", "bg4eng", "", {L"game.exe", L"game4.exe"}, {0x282C6BB7}, {L"game.inf", L"data\\drivedata"}, 0x446D0EFA, L"_MTS_FULL_SCREEN_", "Taito Type X+", "2006",
     WL_GAME_PLAYS, WL_N("Carte JVS, volant Taito sur COM1."), WL_FEATURE_PARTLY, WL_FEATURE_YES},
    {"Chase H.Q. 2", "chasehq2", "", {L"game.exe"}, {0xBE64D00F}, {L"chq2.ini"}, 0, NULL, "Taito Type X2", "2007", WL_GAME_PLAYS,
     WL_N("Carte JVS ; le moteur par les sorties de la carte JVS."), WL_FEATURE_YES, WL_FEATURE_YES},
    {"D1GP Arcade", "d1gp", "", {L"game.exe"}, {0x55A0BD9D}, {L"IFC23.dll", L"game.inf"}, 0, NULL, "Taito Type X2", "2009", WL_GAME_PLAYS,
     WL_N("Carte JVS ; volant DirectInput « Immersion » avec ses effets de retour de force."), WL_FEATURE_PARTLY, WL_FEATURE_YES},
    {"Valve Limit R", "vlimitr", "", {L"launcher.exe"}, {0x919C4D69}, {L"game.inf", L"data\\bin2"}, 0, NULL, "Taito Type X", "2005", WL_GAME_PLAYS,
     WL_N("Carte JVS, volant Taito sur COM1."), WL_FEATURE_PARTLY, WL_FEATURE_YES},
    {"Wacky Races", "wacky", "", {L"launcher.exe"}, {0x52FD5DFD}, {L"wr.ini"}, 0, NULL, "Taito Type X2", "", WL_GAME_PARTLY,
     WL_N("Carte JVS ; le moteur par les sorties de la carte JVS. Ses menus, faits pour 800×600, agrandis à l'écran."), WL_FEATURE_PARTLY, WL_FEATURE_YES},
    {"GTI Club: Supermini Festa!", "gticlub3", "", {L"gti3.exe", L"gti3japkey.exe"}, {0xC0F782AF, 0xE41F76BE}, {L"libacio.dll"}, 0, NULL, "Konami PC", "2008", WL_GAME_PLAYS,
     WL_N("Carte ACIO de Konami, son volant."), WL_FEATURE_PARTLY, WL_FEATURE_YES},
    // Its program is a DLL, run in wl_avsboot.exe (the launcher's); cabinet 2's build of it (jgt_link_cab2.dll) too
    {"Road Fighters 3D", "rf3d", "", {L"jgt.dll", L"jgt_link_cab2.dll"}, {0x68306E6F, 0x94023423}, {L"libavs-win32.dll"}, 0, NULL, "Konami PC", "2010",
     WL_GAME_PLAYS,
     WL_N("Programme jgt.dll lancé par wl_avsboot.exe (AVS, e-Amusement hors ligne). Cartes ACIO de Konami : HBHI "
          "(boutons, levier de vitesses, monnayeur) et HGTH (volant, pédales, moteur du volant), lecteur de "
          "cartes. Vue 2D au lancement (option)."),
     WL_FEATURE_YES, WL_FEATURE_YES, 1},
    // The export build F04:E:A:A:20070330 (td4_go.exe, a patched copy of it, not played)
    {"Thrill Drive 4: Crazy Streets", "td4", "", {L"td4.exe"}, {0xD363889F}, {L"libacio.dll"}, 0, NULL, "Konami PC", "2007", WL_GAME_PLAYS,
     WL_N("Cartes ACIO de Konami : PJEI (boutons, levier, volant, pédales, monnayeur, lampes) et D44H (moteur du volant, "
          "libtd4io.dll). Étalonnage du volant par son moteur à chaque démarrage (environ 40 s)."),
     WL_FEATURE_YES, WL_FEATURE_NO},
    // Global VR's NASCAR, the race alone (its frontend, the Anark player, not played): the disc's 2.0.2
    // (build 068) and NASCAR Racing's 1.1 (disc 050-0136-01), told by their time stamps
    {"NASCAR Team Racing", "nascar", "2.0.2", {L"NASCAR_GVR.exe"}, {0xBEBCEA21}, {NULL}, 0x4C7EC23F, NULL, "Global VR", "2009", WL_GAME_WORK,
     WL_N("La course seule, sans le menu de la borne : un écran de windowsloader fait choisir le circuit avant chaque course, sa voiture "
          "dans les options. GvrIO.dll de Global VR (volant, "
          "pédales, levier à 4 positions, boutons, retour de force), sa clé HASP répondue."),
     WL_FEATURE_PARTLY, WL_FEATURE_NO},
    {"NASCAR Racing", "nascar", "1.1", {L"NASCAR_GVR.exe"}, {0x999502FC}, {NULL}, 0x470BC579, NULL, "Global VR", "2007", WL_GAME_WORK,
     WL_N("La course seule, comme NASCAR Team Racing."), WL_FEATURE_PARTLY, WL_FEATURE_NO},
    // The race alone (-nosql, the launcher's), its frontend (UniverShell2.exe, .NET 1.1) not played
    {"Need for Speed Underground", "nfsu", "1.1", {L"UndergroundGVR.exe"}, {0x9442A1EA}, {NULL}, 0x43C8447B, NULL, "Global VR", "2005",
     WL_GAME_WORK,
     WL_N("La course seule, sans le menu de la borne ni sa base de données (-nosql). GVRInputRaw.dll de Global VR (volant, pédales, "
          "levier en H, boutons, retour de force)."),
     WL_FEATURE_PARTLY, WL_FEATURE_NO},
    // Its time stamp is Unity's own, the same in other games: told by its plugins, as the DLL does
    {"Need for Speed Heat Takedown", "nfsheat", "210212R", {L"Game.exe"}, {0xB27EF839},
     {L"Game_Data\\Managed\\SBK.LEDSystem.LEDControllerLib.dll", L"Game_Data\\Plugins\\x86_64\\matrix64.dll"}, 0, NULL, "Adrenaline PC", "2023", WL_GAME_PARTLY,
     WL_N("Cartes de Sarbakan émulées : volant, pédales et nitro (COM3), bandes de LED (COM4, COM5), projecteur (COM6). La force du volant refaite depuis l'état de la voiture."),
     WL_FEATURE_PARTLY, WL_FEATURE_NO},
    {"Wasteland Racers 2071", "wasteland", "1.6", {L"Arcade.exe"}, {0xA6CD1034}, {L"SDC2.dll", L"Inputs.xml"}, 0, NULL, "Trio Tech PC", "2006", WL_GAME_PLAYS,
     WL_N("Carte SDC2 de Trio Tech : commandes et volant en servo de position."), WL_FEATURE_YES, WL_FEATURE_YES},
    {"Mario Kart Arcade GP DX 1.18", "mkdx", "1.18", {L"MK_AGP3_FINAL.exe"}, {0x280295A6}, {L"bngrw.dll"}, 0x5FB222AA, NULL, "Namco System ES3", "", WL_GAME_PLAYS,
     WL_N("Carte JVS Namco NA-JV (COM3), carte moteur Namco (COM1)."), WL_FEATURE_PARTLY, WL_FEATURE_YES},
    {"Mario Kart Arcade GP DX 1.05", "mkdx", "1.05", {L"MK_AGP3_FINAL.exe"}, {0xC7BD1948, 0x3CED423E}, {NULL}, 0x582179A8, NULL, "Namco System ES3", "", WL_GAME_PARTLY,
     WL_N("Carte JVS Namco NA-JV (COM3), carte moteur Namco (COM1), lecteur de cartes NFC (COM4)."), WL_FEATURE_PARTLY, WL_FEATURE_PARTLY},
    {"Mario Kart Arcade GP DX 1.06.35", "mkdx", "1.06.35", {L"MK_AGP3_FINAL.exe"}, {0x81D94584}, {NULL}, 0x62E76DA6, NULL, "Namco System ES3", "", WL_GAME_PARTLY,
     WL_N("Carte JVS Namco NA-JV (COM3), carte moteur Namco (COM1), lecteur de cartes NFC (COM4)."), WL_FEATURE_PARTLY, WL_FEATURE_PARTLY},
    {"Mario Kart Arcade GP DX 1.06 (USA)", "mkdx", "1.06", {L"MK_AGP3_FINAL.exe"}, {0x2A5F62F3}, {NULL}, 0x582D5E48, NULL, "Namco System ES3", "2016", WL_GAME_PARTLY,
     WL_N("Carte JVS Namco NA-JV (COM3), carte moteur Namco (COM1), lecteur de cartes NFC (COM4)."), WL_FEATURE_PARTLY, WL_FEATURE_PARTLY},
    {"Mario Kart Arcade GP DX 1.10", "mkdx", "1.10", {L"MK_AGP3_FINAL.exe"}, {0x4D386327}, {NULL}, 0x55A38B64, NULL, "Namco System ES3", "", WL_GAME_PLAYS,
     WL_N("Carte JVS Namco NA-JV (COM3), carte moteur Namco (COM1), lecteur de cartes NFC (COM4)."), WL_FEATURE_PARTLY, WL_FEATURE_YES},
    {"Crazy Ride", "crazyride", "1.9.0", {L"CrazyTaxiGame-Win64-Shipping.exe"}, {0x0C97E693}, {NULL}, 0, NULL, WL_N("UNIS PC (64 bits)"), "", WL_GAME_PLAYS,
     WL_N("E/S et volant UNIS, clé de la borne."), WL_FEATURE_PARTLY, WL_FEATURE_YES},
    {"Crazy Speed Arcade", "crazyspeed", "", {L"Client_r.exe"}, {0x42B6AC2D}, {L"ReferenceAppLayer.dll"}, 0, NULL, WL_N("UNIS PC"), "2010",
     WL_GAME_PLAYS, WL_N("Carte d'E/S UNIS game232 (COM1), sa force et sa vibration du volant ; hors ligne, son mode LAN pour le link (IN-STORE TOURNAMENT, choisi au volant). Le release\\dic32u.dll d'un autre chargeur, s'il est là, annulé."), WL_FEATURE_PARTLY,
     WL_FEATURE_YES, 1},
    {"The Fast and the Furious", "fnf", "", {L"sdaemon.exe"}, {0x9AEBF60F}, {NULL}, 0, NULL, "Raw Thrills PC", "2004", WL_GAME_PLAYS,
     WL_N("Carte JAMMA USB de Raw Thrills, son moteur du volant par le port parallèle."),
     WL_FEATURE_PARTLY, WL_FEATURE_YES, 1},
    {"The Fast and the Furious Drift", "fnfdrift", "", {L"sdaemon.exe"}, {0x8467C744, 0x8DB683D1}, {NULL}, 0, NULL, "Raw Thrills PC", "2007", WL_GAME_PLAYS,
     WL_N("Carte JAMMA USB de Raw Thrills, son moteur du volant par le port parallèle ; son écran ramené au 640x480 de ses menus. L'étalonnage du volant et de l'accélérateur gardé par la borne (TeknoParrot) est à refaire dans le menu de test (Calibration)."), WL_FEATURE_YES, WL_FEATURE_YES, 1},
    {"The Fast and the Furious Super Bikes", "fnfsb", "", {L"sdaemon.exe"}, {0x25ED956B}, {NULL}, 0, NULL, "Raw Thrills PC", "2006", WL_GAME_PLAYS,
     WL_N("Moto. Carte JAMMA USB de Raw Thrills."), WL_FEATURE_NO, WL_FEATURE_YES, 1},
    {"The Fast and the Furious Super Bikes 2", "fnfsb2", "", {L"sdaemon.exe"}, {0x66E8AD40}, {NULL}, 0, NULL, "Raw Thrills PC", "2010", WL_GAME_PLAYS,
     WL_N("Moto. Carte H2O USB de Raw Thrills, écrite dans les tables d'entrées du jeu."), WL_FEATURE_NO,
     WL_FEATURE_YES, 1},
    {"The Fast and the Furious SuperCars", "fnfsc", "", {L"sdaemon.exe"}, {0xB01B9D7D}, {NULL}, 0, NULL, "Raw Thrills PC", "2010", WL_GAME_PLAYS,
     WL_N("Carte H2O USB de Raw Thrills, par le SetControl du jeu ; son moteur du volant par le port parallèle."),
     WL_FEATURE_PARTLY, WL_FEATURE_YES, 1},
    {"Nicktoons Nitro Racing", "nicktoons", "", {L"sdaemon.exe"}, {0xEC2F7B39}, {NULL}, 0, NULL, "Raw Thrills PC", "2009", WL_GAME_PLAYS,
     WL_N("Carte JAMMA USB de Raw Thrills, son moteur du volant ; ses calculs 3DNow! joués en SSE2. Étalonnage du volant au premier lancement."),
     WL_FEATURE_PARTLY, WL_FEATURE_YES, 1},
    {"H2Overdrive", "h2overdrive", "", {L"sdaemon.exe"}, {0x30E58AB0}, {NULL}, 0, NULL, "Raw Thrills PC", "2009", WL_GAME_PLAYS,
     WL_N("Bateau. Carte JAMMA USB de Raw Thrills ; force et ressort du volant lus dans le jeu. Étalonnage de la manette des gaz au premier lancement (avant : accélérateur, arrière : frein). En course, BOOST (Nitro ou Start) au départ."),
     WL_FEATURE_PARTLY, WL_FEATURE_YES, 1},
    {"Dirty Drivin'", "dirtydrivin", "1.14", {L"sdaemon.exe"}, {0xA933D4E5, 0x2163043D}, {NULL}, 0, L"-WinPC -Windowed -r 1360x768", "Raw Thrills PC", "2011", WL_GAME_PLAYS,
     WL_N("Clavier de développement et monnayeur du jeu ; force du volant lue dans le jeu ; écran virtuel 1360x768, image sans multiéchantillonnage ; le d3d9.dll de son dossier (un autre chargeur) laissé de côté. Long chargement (2 à 3 min)."),
     WL_FEATURE_PARTLY, WL_FEATURE_YES, 1},
    {"Cars", "cars", "", {L"sdaemon.exe"}, {0xE0444E25}, {NULL}, 0, NULL, "Raw Thrills PC", "2012", WL_GAME_PLAYS,
     WL_N("Carte RIO de Raw Thrills derrière libusb0, clé HASP ; force du volant lue dans le jeu, son moteur par le port parallèle (PortTalk émulé). Étalonnage au premier lancement. Sans gaz au départ, le jeu passe en pilote automatique jusqu'au prochain appui."),
     WL_FEATURE_PARTLY, WL_FEATURE_YES, 1},
    {"Batman", "batman", "", {L"sdaemon.exe"}, {0x0F66E24E}, {NULL}, 0, NULL, "Raw Thrills PC", "2013", WL_GAME_PLAYS,
     WL_N("Carte RIO de Raw Thrills derrière libusb0, contrôle de la clé de la borne ; force du volant lue dans le jeu."),
     WL_FEATURE_YES, WL_FEATURE_YES, 1},
    {"Winter X Games SnoCross", "snocross", "1.58", {L"sdaemon.exe"}, {0x873E033B}, {NULL}, 0, NULL, "Raw Thrills PC", "2022", WL_GAME_PLAYS,
     WL_N("Motoneige. Sans carte USB : commandes par la fonction SetControl du jeu, pièges de la protection retirés ; force du guidon lue dans le jeu ; lancé depuis une copie de son programme à plus de 2 Go (dans le dossier d'écriture). En link, une borne lance la course, l'autre la rejoint."),
     WL_FEATURE_PARTLY, WL_FEATURE_YES, 1},
    {"Storm Racer G", "srg", "", {L"racing.exe"}, {0xE5A27313}, {L"usb_io.dll"}, 0, NULL, "Sega (PC)", "", WL_GAME_PARTLY,
     WL_N("Carte USB par usb_io.dll ; vidéos noires sans le décodeur WMV."), WL_FEATURE_PARTLY, WL_FEATURE_YES},
    {"Storm Rider", "stormrider", "1.2.6", {L"motobike.exe"}, {0xED34CEB0}, {L"motobikeio.dll"}, 0, NULL, "Wahlap (PC)", "2013", WL_GAME_PLAYS,
     WL_N("Moto. Carte par motobikeio.dll, clé HASP par Lock.dll."),
     WL_FEATURE_NO, WL_FEATURE_YES},
    {"Initial D Arcade Stage Zero Ver.1.31", "idz", "1.31", {L"InitialD0_DX11_Nu.exe"}, {0xCF32AFCE}, {L"amdaemon.exe"}, 0x5BAB5915, NULL, WL_N("Sega Nu (64 bits)"), "2017",
     WL_GAME_PARTLY,
     WL_N("Plateforme Nu (amdaemon, carte AMEX), carte JVS, levier en H, carte du volant (COM1), lampes (COM11), "
          "server box du magasin. Cartes Aime et profils avec un serveur (TITLE_HOST) ; sans lui, partie invité."), WL_FEATURE_YES, WL_FEATURE_PARTLY},
    {"Initial D Arcade Stage Zero Ver.2", "idz", "2.30", {L"InitialD0_DX11_Nu.exe"}, {0xC7F92CFF}, {L"amdaemon.exe"}, 0, NULL, WL_N("Sega Nu (64 bits)"), "2017", WL_GAME_PARTLY,
     WL_N("Plateforme Nu (amdaemon, carte AMEX), carte JVS, levier en H, carte du volant (COM1), lampes (COM11), "
          "server box du magasin. Cartes Aime et profils avec un serveur (TITLE_HOST) ; sans lui, partie invité."), WL_FEATURE_YES, WL_FEATURE_YES},
    {"Frenzy Express", "frenzyexpress", "", {L"xwin.exe"}, {0xDBAF1475}, {L"xio.dll"}, 0, NULL, "Uniana (PC)", "2001", WL_GAME_PLAYS,
     WL_N("Trottinette. Carte par xio.dll : guidon, poussées gauche et droite (l'accélérateur les alterne), frein, moteur du guidon."),
     WL_FEATURE_PARTLY, WL_FEATURE_NO},
    {"Sega World Drivers Championship", "swdc", "", {L"Todoroki-Win64-Shipping.exe"}, {0x3A971F3C}, {NULL}, 0, L"-windowed", WL_N("Sega ALLS (64 bits)"), "", WL_GAME_PARTLY,
     WL_N("Plateforme ALLS (amdaemon), borne complète (tableau de bord : boutons du volant, vitesse ; carte LED) "
          "ou mini (option CABINET), retour de force par la carte du volant sur COM1. Cartes Aime et profils avec "
          "un serveur (TITLE_HOST) ; sans lui, partie invité. Le serveur de matching ne trouve pas d'adversaire : "
          "pas de course en ligne."), WL_FEATURE_PARTLY, WL_FEATURE_PARTLY},
    {"Initial D THE ARCADE", "idac", "", {L"GameProject-Win64-Shipping.exe"}, {0}, {L"..\\..\\..\\..\\AMDaemon\\amdaemon.exe"}, 0,
     L"launch=Cabinet ABSLOG=\"..\\..\\..\\..\\..\\Userdata\\GameProject.log\" -Master -UserDir=\"..\\..\\..\\Userdata\" -NotInstalled -UNATTENDED",
     WL_N("Sega ALLS (64 bits)"), "2021", WL_GAME_PARTLY,
     WL_N("Plateforme ALLS (amdaemon), carte d'E/S IO4, levier en H, lecteur Aime (COM3), carte moteur (COM1), "
          "lampes (COM2). Cartes et profils avec un serveur, ArcServer ou ARTEMiS (TITLE_HOST) ; sans lui, ALL.Net "
          "et Aime répondus sur ce PC. À essayer."),
     WL_FEATURE_PARTLY, WL_FEATURE_PARTLY},
    {"Wangan Midnight Maximum Tune 6", "wmmt6", "", {L"wmn6r.exe"}, {0xC4B9C773}, {NULL}, 0, NULL, WL_N("Namco System ES3X (64 bits)"), "2018", WL_GAME_PARTLY,
     WL_N("Clé HASP (identifiant 2808), carte JVS Namco, terminal de salle joué, lecteur Banapass (carte émulée ou vraie) : course en mode "
          "Story, levier en H. Retour de force par la carte du volant sur COM1, une fois STEERING POWER mis à ON "
          "dans le menu de test. Reste la caméra ; le jeu en ligne (cartes, profils) n'est pas vérifié."), WL_FEATURE_YES, WL_FEATURE_YES},
    {"Wangan Midnight Maximum Tune 5 DX+", "wmmt5dxp", "", {L"wmn5r.exe"}, {0x32E089BC}, {L"hasp_windows_x64_106482.dll"}, 0, NULL, WL_N("Namco System ES3X (64 bits)"), "2016",
     WL_GAME_PARTLY,
     WL_N("Clé HASP (identifiant 2783), carte JVS Namco, terminal de salle joué : course en mode Story, levier en H. Retour de "
     "force par la carte du volant sur COM1, une fois STEERING POWER mis à ON dans le menu de test. Restent le lecteur de "
     "cartes et la caméra."), WL_FEATURE_YES, WL_FEATURE_YES},
    {"Wangan Midnight Maximum Tune 5", "wmmt5", "", {L"wmn5r.exe"}, {0x51060B63}, {NULL}, 0, NULL, WL_N("Namco System ES3X (64 bits)"), "2014", WL_GAME_PARTLY,
     WL_N("Clé HASP, carte JVS Namco, terminal de salle joué : course en mode Story, levier en H. Retour de force par la "
     "carte du volant sur COM1, une fois « ステアリング反力の使用 » mis à ON dans le menu de test. Restent le lecteur "
     "de cartes et la caméra."), WL_FEATURE_YES, WL_FEATURE_YES},
};

const int g_wlKnownGameCount = (int)(sizeof g_wlKnownGames / sizeof g_wlKnownGames[0]);

int wl_known_program_name(const wchar_t *name)
{
    for (int i = 0; i < g_wlKnownGameCount; i++)
        for (int k = 0; k < 3 && g_wlKnownGames[i].exes[k]; k++)
            if (!_wcsicmp(name, g_wlKnownGames[i].exes[k]))
                return 1;
    return 0;
}

int wl_pe_header(const wchar_t *path, WlPeHeader *pe)
{
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return -1;
    IMAGE_DOS_HEADER dos;
    // the signature (4), the file header (20), then the optional header up to its subsystem (at 68)
    unsigned char nt[4 + sizeof(IMAGE_FILE_HEADER) + 70];
    DWORD rd;
    int read = ReadFile(f, &dos, sizeof dos, &rd, NULL) && rd == sizeof dos && dos.e_magic == IMAGE_DOS_SIGNATURE &&
               SetFilePointer(f, dos.e_lfanew, NULL, FILE_BEGIN) != INVALID_SET_FILE_POINTER && ReadFile(f, nt, sizeof nt, &rd, NULL) &&
               rd == sizeof nt && *(const DWORD *)nt == IMAGE_NT_SIGNATURE;
    CloseHandle(f);
    if (!read)
        return 0;
    const IMAGE_FILE_HEADER *fh = (const IMAGE_FILE_HEADER *)(nt + 4);
    pe->machine = fh->Machine;
    pe->timeDateStamp = fh->TimeDateStamp;
    pe->characteristics = fh->Characteristics;
    pe->subsystem = *(const WORD *)(nt + 4 + sizeof(IMAGE_FILE_HEADER) + 68);
    return 1;
}

// The PE header's time stamp, 0 when the file is not a program
static DWORD pe_stamp(const wchar_t *path)
{
    WlPeHeader pe;
    return wl_pe_header(path, &pe) > 0 ? pe.timeDateStamp : 0;
}

const WlKnownGame *wl_known_game(const wchar_t *exePath, int *otherVersion)
{
    const WlKnownGame *almost = NULL;
    if (otherVersion)
        *otherVersion = 0;
    const wchar_t *base = wcsrchr(exePath, L'\\');
    base = base ? base + 1 : exePath;
    wchar_t dir[MAX_PATH];
    wcsncpy_s(dir, MAX_PATH, exePath, base - exePath);
    for (int i = 0; i < g_wlKnownGameCount; i++)
    {
        const WlKnownGame *g = &g_wlKnownGames[i];
        int named = 0;
        for (int k = 0; k < 3 && g->exes[k]; k++)
            named |= !_wcsicmp(base, g->exes[k]);
        if (!named)
            continue;
        int all = 1;
        for (int k = 0; k < 3 && g->markers[k] && all; k++)
        {
            wchar_t marker[MAX_PATH];
            swprintf(marker, MAX_PATH, L"%s%s", dir, g->markers[k]);
            all = GetFileAttributesW(marker) != INVALID_FILE_ATTRIBUTES;
        }
        if (all && g->byCrc)
        {
            DWORD crc = wl_file_crc32(exePath);
            for (int k = 0; k < 3 && g->crc32[k]; k++)
                if (crc == g->crc32[k])
                    return g;
            continue; // another program of that name: not this game
        }
        if (all && (!g->stamp || pe_stamp(exePath) == g->stamp))
            return g;
        if (all && !almost)
            almost = g;
    }
    if (almost && otherVersion)
        *otherVersion = 1;
    return otherVersion ? almost : NULL;
}

int wl_known_versions(const WlKnownGame *game, const char *unnumbered, char *buf, size_t size)
{
    const char *versions[16];
    int n = 0, any = 0;
    for (int i = 0; i < g_wlKnownGameCount && n < 16; i++)
        if (!strcmp(g_wlKnownGames[i].name, game->name))
        {
            versions[n++] = g_wlKnownGames[i].version[0] ? g_wlKnownGames[i].version : unnumbered;
            any |= g_wlKnownGames[i].version[0] != 0;
        }
    // In order (1.10 before 1.18), the unnumbered ones last
    for (int i = 1; i < n; i++)
        for (int k = i; k > 0 && (versions[k - 1] == unnumbered || (versions[k] != unnumbered && strcmp(versions[k - 1], versions[k]) > 0)); k--)
        {
            const char *t = versions[k];
            versions[k] = versions[k - 1];
            versions[k - 1] = t;
        }
    buf[0] = 0;
    for (int i = 0; i < n; i++)
        if (!i || strcmp(versions[i], versions[i - 1]))
            snprintf(buf + strlen(buf), size - strlen(buf), "%s%s", buf[0] ? ", " : "", versions[i]);
    return any;
}
