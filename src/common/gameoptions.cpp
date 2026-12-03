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

// The games' own options (gameoptions.h): every module's table, for the DLL (its module takes it by
// name, wl_game_use_options, and adds the callbacks only the DLL has) and for the picker, which shows
// and saves them without starting the game. Their texts in French (WL_N), translated where shown.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gameoptions.h"
#include "imgui.h"
#include "lang.h"

// The camera (src/hook/camera.cpp, camera.h): auto, the still picture; the DLL adds the PC's cameras
const char g_wlCameraLabel[] = WL_N("Caméra");
const char g_wlCameraHelp[] =
    WL_N("Les photos des joueurs (le link de Daytona ne tient pas sans caméra). Auto : la caméra du PC, sinon l'image fixe. Image fixe : une "
         "caméra émulée qui montre l'image ci-dessous. Ou une caméra du PC par son nom (l'image fixe si elle ne s'ouvre pas).");
const char g_wlCameraPictureLabel[] = WL_N("Image fixe (JPG ou PNG)");
const char g_wlCameraPictureHelp[] = WL_N("Le chemin de l'image de la caméra émulée ; vide : une image noire.");
const WlOptionChoice g_wlCameraChoicesBase[] = {
    {"AUTO", WL_N("Auto (la caméra du PC, sinon l'image fixe)")},
    {"PICTURE", WL_N("Image fixe")},
    {NULL, NULL},
};

#define WL_CAMERA_OPTIONS                                                                                                                     \
    {"CAMERA", g_wlCameraLabel, g_wlCameraHelp, WL_OPTION_CHOICE, g_wlCameraChoicesBase, 0, 0, "AUTO", 1, NULL},                             \
    {                                                                                                                                         \
        "CAMERA_PICTURE", g_wlCameraPictureLabel, g_wlCameraPictureHelp, WL_OPTION_TEXT, NULL, 0, 0, "", 1, NULL                              \
    }

// The real card reader (src/hook/nfcreader.cpp, nfcreader.h): its options in every card game's table
const char g_wlNfcLabel[] = WL_N("Lecteur de cartes");
const char g_wlNfcHelp[] =
    WL_N("Émulé : la carte des options du jeu, posée par Insert (ou P1_Card). Les autres : une vraie carte (Aime, Banapass, FeliCa) "
         "posée sur un vrai lecteur du PC : PC/SC (ACR122U, Sony RC-S300 ou RC-S380...), une carte PN532 sur un port série, ou un "
         "lecteur Aime de Sega (ou Arduino) sur un port série. Pris au prochain lancement.");
const char g_wlNfcDeviceLabel[] = WL_N("Nom du lecteur ou port série");
const char g_wlNfcDeviceHelp[] =
    WL_N("PC/SC : une partie du nom du lecteur (ACR122), vide pour le premier trouvé. PN532 et lecteur Sega : son port, COM5 (COM5:38400 "
         "pour une autre vitesse que 115200). Pris au prochain lancement.");
const WlOptionChoice g_wlNfcChoices[] = {
    {"EMULATED", WL_N("Carte émulée (Insert)")},
    {"PCSC", WL_N("Vrai lecteur PC/SC")},
    {"PN532", WL_N("Vrai lecteur PN532 (port série)")},
    {"SEGA", WL_N("Vrai lecteur Aime de Sega (port série)")},
    {NULL, NULL},
};

// alls.cpp's
static const WlOptionChoice g_allsLanguages[] = {
    {"ENGLISH", WL_N("English")},
    {"JAPANESE", WL_N("Japanese")},
    {"CHINESE", WL_N("Chinese")},
    {NULL, NULL},
};
static const WlOptionChoice g_swdcCabinets[] = {
    {"CABINET", WL_N("Cabinet")},
    {"MINI", WL_N("MiniCabinet")},
    {NULL, NULL},
};

static const WlOptionChoice g_titleServers[] = {
    {"LOCAL", WL_N("Local (windowsloader)")},
    {"ARTEMIS", WL_N("Artemis")},
    {NULL, NULL},
};

// The emulated Sega servoboard's strength for this game (servoboard.cpp): its full strength, and this
// game's own gain, the default for its torques as measured on the cabinet
static const char g_sbFullLabel[] = WL_N("Carte moteur à pleine force");
static const char g_sbFullHelp[] = WL_N("Coché : la carte moteur émulée donne toute sa force, quel que soit le plafond que le jeu lui "
                                        "règle (la moitié sur une vraie borne récente, trop peu pour une carte Model 2/3 par "
                                        "BackForceFeeder ou un volant du commerce). Décoché : comme njz3. Pris au prochain lancement.");
static const char g_sbGainLabel[] = WL_N("Force du volant (couple et vibrations)");
static const char g_sbGainHelp[] = WL_N("La force du couple et des vibrations de la carte moteur pour ce jeu, en %, avant les gains de "
                                        "[ForceFeedback] et la Force de controls.ini (le ressort et l'amortissement n'en dépendent "
                                        "pas). Le journal note le couple le plus fort que le jeu demande. Pris au prochain lancement.");
#define WL_SERVOBOARD_OPTIONS(gain)                                                                \
    {"FFB_FULL", g_sbFullLabel, g_sbFullHelp, WL_OPTION_BOOL, NULL, 0, 0, "true", 1, NULL, NULL},  \
    {"FFB_GAIN", g_sbGainLabel, g_sbGainHelp, WL_OPTION_INT, NULL, 0, 400, gain, 1, NULL, NULL}

static const WlGameOption g_swdcOptions[] = {
    {"CABINET", WL_N("Type de borne"),
     WL_N("Cabinet : la borne complète, avec son tableau de bord (les boutons du volant, la vitesse) et sa carte LED, et leurs sorties "
          "réseau. MiniCabinet : la petite borne, comme sous TeknoParrot, sans eux. Pris au prochain lancement du jeu."),
     WL_OPTION_CHOICE, g_swdcCabinets, 0, 0, "CABINET", 1, NULL},
    {"LANGUAGE", WL_N("Langue des messages d'amdaemon"),
     WL_N("Les écrans d'erreur et d'avertissement de la plateforme (Error 4103...). Les textes du jeu restent en japonais."),
     WL_OPTION_CHOICE, g_allsLanguages, 0, 0, "ENGLISH", 1, NULL},
    {"TITLE_SERVER", WL_N("Serveur titre"),
     WL_N("LOCAL : ABaaS dans windowsloader. ARTEMIS : le jeu et Aime parlent à ton serveur (hôte et port ci-dessous, Aimedb :22345). "
          "ALL.Net d'amdaemon reste local. Pris au prochain lancement."),
     WL_OPTION_CHOICE, g_titleServers, 0, 0, "ARTEMIS", 1, NULL},
    {"TITLE_HOST", WL_N("Hôte du serveur"),
     WL_N("IP ou nom d'hôte d'Artemis (sans http:// ni port). Exemple : 192.168.10.3 ou srv.idac.legitech.ovh. Pris au prochain lancement."),
     WL_OPTION_TEXT, NULL, 0, 0, "srv.idac.legitech.ovh", 1, NULL},
    {"TITLE_PORT", WL_N("Port du serveur"),
     WL_N("Port HTTP du titre ABaaS, 80 en général. Pris au prochain lancement."),
     WL_OPTION_TEXT, NULL, 0, 0, "80", 1, NULL},
    {"AIME_ACCESS_CODE", WL_N("Numéro de carte Aime"),
     WL_N("Les 20 chiffres de ta carte virtuelle. Insert (ou P1_Card) la pose sur le lecteur. Un numéro différent = un autre compte."),
     WL_OPTION_TEXT, NULL, 0, 0, "", 0, NULL},
    WL_CARD_READER_OPTIONS,
    {"FREE_PLAY", WL_N("Jeu gratuit"),
     WL_N("Décoché : une partie par pièce. Écrit au lancement dans la mémoire de la borne, là où le menu de test du système le met "
          "(COIN ASSIGNMENTS). La toute première fois, pris au lancement suivant."),
     WL_OPTION_BOOL, NULL, 0, 0, "true", 1, NULL},
    WL_SERVOBOARD_OPTIONS("100"),
    {"LINK", WL_N("Link en LAN (adresses des PC)"),
     WL_N("Les adresses réelles des PC des bornes, la principale d'abord, la même ligne sur chacun : 192.168.10.118,192.168.10.119. "
          "Vide : la borne reste seule. Chaque PC trouve sa place par son adresse. Pris au prochain lancement."),
     WL_OPTION_TEXT, NULL, 0, 0, "", 1, NULL},
};

// Initial D Zero's: amdaemon's language, its server (ALL.Net, Aime and the UserDB, all on the same host) and
// its Aime card, as SWDC's
static const WlGameOption g_idzOptions[] = {
    {"LANGUAGE", WL_N("Langue des messages d'amdaemon"), WL_N("Les écrans d'erreur et d'avertissement de la plateforme."), WL_OPTION_CHOICE,
     g_allsLanguages, 0, 0, "ENGLISH", 1, NULL},
    {"TITLE_SERVER", WL_N("Serveur"),
     WL_N("ARTEMIS : le jeu joue en ligne sur ton serveur (ArcServer ou ARTEMiS : ALL.Net, Aime :22345 et la UserDB :10000 sur l'hôte "
          "ci-dessous). LOCAL : hors ligne. Pris au prochain lancement."),
     WL_OPTION_CHOICE, g_titleServers, 0, 0, "ARTEMIS", 1, NULL},
    {"TITLE_HOST", WL_N("Hôte du serveur"),
     WL_N("IP ou nom d'hôte du serveur (sans http:// ni port). Exemple : 192.168.10.3 ou srv.idac.legitech.ovh. Pris au prochain lancement."),
     WL_OPTION_TEXT, NULL, 0, 0, "srv.idac.legitech.ovh", 1, NULL},
    {"TITLE_PORT", WL_N("Port du serveur"), WL_N("Port HTTP d'ALL.Net sur ce serveur, 80 en général. Pris au prochain lancement."),
     WL_OPTION_TEXT, NULL, 0, 0, "80", 1, NULL},
    {"AIME_ACCESS_CODE", WL_N("Numéro de carte Aime"),
     WL_N("Les 20 chiffres de ta carte virtuelle. Insert (ou P1_Card) la pose sur le lecteur. Un numéro différent = un autre profil."),
     WL_OPTION_TEXT, NULL, 0, 0, "", 0, NULL},
    WL_CARD_READER_OPTIONS,
    {"FREE_PLAY", WL_N("Jeu gratuit"),
     WL_N("Décoché : une partie par pièce. Écrit au lancement dans la mémoire de la borne, là où le menu de test du système le met "
          "(COIN ASSIGNMENTS). La toute première fois, pris au lancement suivant."),
     WL_OPTION_BOOL, NULL, 0, 0, "true", 1, NULL},
    WL_SERVOBOARD_OPTIONS("100"),
};

// Initial D THE ARCADE's: the game's language, its cabinet (the DIP switches), its server, its card,
// its motor's effects and its IndRun.dll's patches
static const WlOptionChoice g_idacCultures[] = {
    {"JA", WL_N("Japonais")},
    {"EN", WL_N("Anglais")},
    {NULL, NULL},
};

static const WlOptionChoice g_idacCabinets[] = {
    {"DZERO", WL_N("Borne Initial D Zero (lecteur Aime 837-15286)")},
    {"SWDC", WL_N("Borne SWDC (lecteur Aime 837-15396)")},
    {NULL, NULL},
};

static const WlOptionChoice g_idacSeats[] = {
    {"S", WL_N("Seul (une borne)")},
    {"1", WL_N("Siège 1")},
    {"2", WL_N("Siège 2")},
    {"3", WL_N("Siège 3")},
    {"4", WL_N("Siège 4")},
    {NULL, NULL},
};

static const WlGameOption g_idacOptions[] = {
    {"CULTURE", WL_N("Langue du jeu"), WL_N("Les textes du jeu (-culture=ja ou en). Pris au prochain lancement."), WL_OPTION_CHOICE, g_idacCultures, 0,
     0, "JA", 1, NULL},
    {"LANGUAGE", WL_N("Langue des messages d'amdaemon"), WL_N("Les écrans d'erreur et d'avertissement de la plateforme."), WL_OPTION_CHOICE,
     g_allsLanguages, 0, 0, "ENGLISH", 1, NULL},
    {"CABINET_TYPE", WL_N("Type de borne (DIP 2)"),
     WL_N("Le meuble que le jeu croit avoir, et son lecteur de cartes : celui d'Initial D Zero ou celui de SWDC. Pris au prochain lancement."),
     WL_OPTION_CHOICE, g_idacCabinets, 0, 0, "DZERO", 1, NULL},
    {"SEAT", WL_N("Siège (DIP 1, 3, 4 et 5)"),
     WL_N("Seul : une borne sans les autres. 1 à 4 : sa place dans le magasin, chaque PC la sienne ; le siège 1 sert aussi de serveur de "
          "livraison. Écrit dans le sysfile.dat d'AMFS. Pris au prochain lancement."),
     WL_OPTION_CHOICE, g_idacSeats, 0, 0, "S", 1, NULL},
    {"FREE_PLAY", WL_N("Jeu gratuit"), WL_N("Décoché : une partie par pièce. Écrit dans le sysfile.dat d'AMFS. Pris au prochain lancement."),
     WL_OPTION_BOOL, NULL, 0, 0, "true", 1, NULL},
    {"TITLE_SERVER", WL_N("Serveur"),
     WL_N("ARTEMIS : le jeu joue en ligne sur ton serveur (ArcServer ou ARTEMiS : ALL.Net, Aime :22345, le titre et le matching sur "
          "l'hôte ci-dessous). LOCAL : hors ligne. Pris au prochain lancement."),
     WL_OPTION_CHOICE, g_titleServers, 0, 0, "ARTEMIS", 1, NULL},
    {"TITLE_HOST", WL_N("Hôte du serveur"),
     WL_N("IP ou nom d'hôte du serveur (sans http:// ni port). Exemple : 192.168.10.3 ou srv.idac.legitech.ovh. Pris au prochain lancement."),
     WL_OPTION_TEXT, NULL, 0, 0, "srv.idac.legitech.ovh", 1, NULL},
    {"TITLE_PORT", WL_N("Port du serveur"), WL_N("Port HTTP d'ALL.Net sur ce serveur, 80 en général. Pris au prochain lancement."),
     WL_OPTION_TEXT, NULL, 0, 0, "80", 1, NULL},
    {"AIME_ACCESS_CODE", WL_N("Numéro de carte Aime"),
     WL_N("Les 20 chiffres de ta carte virtuelle. Insert (ou P1_Card) la pose sur le lecteur. Un numéro différent = un autre profil."),
     WL_OPTION_TEXT, NULL, 0, 0, "", 0, NULL},
    WL_CARD_READER_OPTIONS,
    {"FFB_CONSTANT", WL_N("Force du volant (couple)"),
     WL_N("Le couple que la carte moteur demande, en % (100 : comme le jeu le demande). Pris au prochain lancement."), WL_OPTION_INT, NULL,
     0, 400, "100", 1, NULL},
    {"FFB_RUMBLE", WL_N("Vibrations"), WL_N("Les vibrations de la route et des chocs, en %. Pris au prochain lancement."), WL_OPTION_INT, NULL, 0,
     400, "100", 1, NULL},
    {"FFB_DAMPER", WL_N("Amortissement"), WL_N("La résistance du volant à sa rotation, en %. Pris au prochain lancement."), WL_OPTION_INT, NULL,
     0, 400, "100", 1, NULL},
    {"FFB_CENTERING", WL_N("Rappel au centre"),
     WL_N("Avec l'amortissement, le volant ramené au centre comme sur une borne, en %. 0 : pas de rappel. Pris au prochain lancement."),
     WL_OPTION_INT, NULL, 0, 400, "100", 1, NULL},
    {"INDRUN_PATCH", WL_N("Patchs d'IndRun.dll (fichier spike)"),
     WL_N("Le fichier de patchs de segatools pour ta version (indrun-321.txt...). Vide : le premier indrun*.txt du dossier AMDaemon. "
          "Pris au prochain lancement."),
     WL_OPTION_TEXT, NULL, 0, 0, "", 1, NULL},
};
// codemasters.cpp's
static const WlGameOption g_showdownOptions[] = {
    {"CABINET", WL_N("Numéro de la borne (link)"),
     WL_N("Sa place dans le link, chaque borne la sienne ; 0 : trouvée par l'adresse du PC dans LINK (la liste des adresses des bornes, "
          "dans le fichier)."),
     WL_OPTION_INT, NULL, 0, 8, "0", 1, NULL},
};
static const WlGameOption g_gridOptions[] = {
    {"CABINET", WL_N("Numéro de la borne (link)"),
     WL_N("Sa place dans le link, chaque borne la sienne ; 0 : trouvée par l'adresse du PC dans LINK (la liste des adresses des bornes, "
          "dans le fichier)."),
     WL_OPTION_INT, NULL, 0, 6, "0", 1, NULL},
};

// daytona.cpp's
static const WlOptionChoice g_daytonaFfb[] = {
    {"BOARD", WL_N("Carte moteur de la borne")},
    {"PORT", WL_N("Octet du port parallèle")},
    {NULL, NULL},
};
static const WlGameOption g_daytonaOptions[] = {
    {"FFB", WL_N("Retour de force"),
     WL_N("Carte moteur de la borne : la carte de Daytona USA jouée d'après les commandes du jeu et la position du volant, avec le "
          "ressort du panneau (comme sm2-emu). Octet du port parallèle : la force que le jeu envoie au moteur, son centrage fait de "
          "forces constantes d'une image à l'autre, qui peut faire osciller un volant puissant."),
     WL_OPTION_CHOICE, g_daytonaFfb, 0, 0, "BOARD", 0, NULL},
    {"DRIVE_DIP", WL_N("Puissance de la carte (interrupteurs)"),
     WL_N("Les interrupteurs de la carte moteur : chaque cran ajoute 4 à la puissance des effets."), WL_OPTION_INT, NULL, 0, 7, "0", 0,
     NULL},
    {"PANEL_SPRING", WL_N("Ressort du panneau (%)"),
     WL_N("Le ressort mécanique du volant de la borne, qui le ramène au centre sans le moteur."), WL_OPTION_INT, NULL, 0, 100, "20", 0,
     NULL},
    {"CABINET", WL_N("Numéro de la borne (link)"),
     WL_N("Sa place dans le link, chaque borne la sienne ; 0 : trouvée par l'adresse du PC dans LINK (la liste des adresses des bornes, "
          "dans le fichier)."),
     WL_OPTION_INT, NULL, 0, 8, "0", 1, NULL},
    WL_CAMERA_OPTIONS,
};

// fordracing.cpp's
static const WlGameOption g_fordracingOptions[] = {
    {"CABINET", WL_N("Numéro de la borne (link)"),
     WL_N("Sa place dans le link, chaque borne la sienne ; 0 : trouvée par l'adresse du PC dans LINK (la liste des adresses des bornes, "
          "dans le fichier)."),
     WL_OPTION_INT, NULL, 0, 8, "0", 1, NULL},
};

// konami.cpp's
static const WlGameOption g_gticlub3Options[] = {
    {"CABINET", WL_N("Numéro de la borne (link)"),
     WL_N("Sa place dans le link, chaque borne la sienne ; 0 : trouvée par l'adresse du PC dans LINK (la liste des adresses des bornes, "
          "dans le fichier)."),
     WL_OPTION_INT, NULL, 0, 8, "0", 1, NULL},
};

// namco.cpp's
static const WlGameOption g_wmmt5Options[] = {
    {"HOLD_GEAR", WL_N("Garder le rapport"),
     WL_N("Le rapport reste engagé quand le levier en H est lâché, pour un levier dont les positions ne tiennent pas."), WL_OPTION_BOOL, NULL, 0, 0, "false", 0, NULL},
    {"CABINET", WL_N("Numéro de la borne (link)"),
     WL_N("Sa place dans le link, chaque borne la sienne ; 0 : trouvée par l'adresse du PC dans LINK (la liste des adresses des bornes, "
          "dans le fichier)."),
     WL_OPTION_INT, NULL, 0, 8, "0", 1, NULL},
};
// namco.cpp's Mario Kart DX and its AMAuthd (ALL.Net)
#define MKDX_CABINET_OPTION                                                                                                             \
    {"CABINET", WL_N("Numéro de la borne (link)"),                                                                                      \
     WL_N("Sa place dans le link, chaque borne la sienne ; 0 : trouvée par l'adresse du PC dans LINK (la liste des adresses des bornes, " \
          "dans le fichier)."),                                                                                                         \
     WL_OPTION_INT, NULL, 0, 4, "0", 1, NULL}

#define MKDX_AUTH_OPTION                                                                                                                \
    {"AUTH_SERVER", WL_N("Serveur ALL.Net (en ligne)"),                                                                                 \
     WL_N("IP de ton serveur (ArcServer, ARTEMiS) pour AMAuthd, le démon d'authentification de la borne : naominet.jp lui est envoyé. " \
          "Vide : le jeu reste hors ligne. Pris au prochain lancement."),                                                               \
     WL_OPTION_TEXT, NULL, 0, 0, "", 1, NULL}

#define MKDX_CARD_OPTIONS                                                                                                                   {"BANAPASS_ACCESS_CODE", WL_N("Numéro de carte Banapass"),                                                                               WL_N("Les 20 chiffres de ta carte virtuelle. Insert (ou P1_Card) la pose sur le lecteur. Un numéro différent = un autre profil."),       WL_OPTION_TEXT, NULL, 0, 0, "", 0, NULL},                                                                          {"BANAPASS_CHIP_ID", WL_N("Identifiant de puce Banapass"),                                                                               WL_N("32 chiffres hexadécimaux, l'identifiant de la puce de la carte."), WL_OPTION_TEXT, NULL, 0, 0,                                    "", 0, NULL}

// The link's cabinets (read by mkdx_settings), as SWDC's: the same line on each PC
#define MKDX_LINK_OPTION                                                                                                                \
    {"LINK", WL_N("Link en LAN (adresses des PC)"),                                                                                     \
     WL_N("Les adresses réelles des PC des bornes, la principale d'abord, la même ligne sur chacun : 192.168.10.118,192.168.10.119. "     \
          "Vide : la borne reste seule. Chaque PC trouve sa place par son adresse. Pris au prochain lancement."),                         \
     WL_OPTION_TEXT, NULL, 0, 0, "", 1, NULL}

static const WlGameOption g_mkdxOptions[] = {
    MKDX_CABINET_OPTION,
    MKDX_LINK_OPTION,
    MKDX_AUTH_OPTION,
    MKDX_CARD_OPTIONS,
    WL_CARD_READER_OPTIONS,
    WL_CAMERA_OPTIONS,
};


// Wangan Midnight 6: Wangan 5's, and its Banapass reader (bngrw.dll, as Mario Kart DX 1.18's): the
// emulated card or a real one (nfcreader.h)
static const WlGameOption g_wmmt6Options[] = {
    {"HOLD_GEAR", WL_N("Garder le rapport"),
     WL_N("Le rapport reste engagé quand le levier en H est lâché, pour un levier dont les positions ne tiennent pas."), WL_OPTION_BOOL, NULL, 0, 0, "false", 0, NULL},
    {"CABINET", WL_N("Numéro de la borne (link)"),
     WL_N("Sa place dans le link, chaque borne la sienne ; 0 : trouvée par l'adresse du PC dans LINK (la liste des adresses des bornes, "
          "dans le fichier)."),
     WL_OPTION_INT, NULL, 0, 8, "0", 1, NULL},
    MKDX_CARD_OPTIONS,
    WL_CARD_READER_OPTIONS,
};

static const WlGameOption g_amauthdOptions[] = {
    MKDX_AUTH_OPTION,
};
static const WlGameOption g_mkdx105Options[] = {
    MKDX_CABINET_OPTION,
    {"CAMERA_WHEEL_ON", WL_N("Caméra et retour de force activés"),
     WL_N("Coché : NAMCAM et STEERING WHEEL REACTION (GAME OPTIONS du menu de test) mis à ON à chaque démarrage, sans changer le "
          "fichier des réglages du jeu. Décoché : les réglages du jeu tels qu'ils sont."),
     WL_OPTION_BOOL, NULL, 0, 0, "true", 1, NULL},
    WL_CARD_READER_OPTIONS,
    WL_CAMERA_OPTIONS,
};
// Initial D 8's shop network: the cabinet finds its server box by a broadcast to
// 192.168.37.255:51457 (STORE_SERVER_PORT + 10, its "WatchReport"), then talks to the address that
// answered; without a box it stays off the network (kSM_STORE_NETWORK_NG) and never asks ALL.Net.
// The box's own program does not run off its platform: ARTEMIS sends the broadcast to TITLE_HOST
// (ArcServer's titles/id8 answers as the box).
static const WlOptionChoice g_id8Servers[] = {
    {"LOCAL", WL_N("Hors ligne (windowsloader)")},
    {"ARTEMIS", WL_N("Artemis / ArcServer")},
    {NULL, NULL},
};

static const WlGameOption g_id8Options[] = {
    {"TITLE_SERVER", WL_N("Serveur"),
     WL_N("LOCAL : la borne reste hors ligne (pas de server box). ARTEMIS : la borne trouve sa server box et ses serveurs sur ton serveur "
          "(hôte ci-dessous). Pris au prochain lancement."),
     WL_OPTION_CHOICE, g_id8Servers, 0, 0, "ARTEMIS", 1, NULL},
    {"TITLE_HOST", WL_N("Hôte du serveur"),
     WL_N("IP ou nom d'hôte d'ArcServer (sans http:// ni port). Exemple : srv.idac.legitech.ovh. Pris au prochain lancement."),
     WL_OPTION_TEXT, NULL, 0, 0, "srv.idac.legitech.ovh", 1, NULL},
    {"TITLE_PORT", WL_N("Port du serveur"),
     WL_N("Port HTTP d'ArcServer (8088 en swap, derrière le proxy ; 80 si Nginx route déjà). Pris au prochain lancement."), WL_OPTION_TEXT, NULL, 0,
     0, "8088", 1, NULL},
    {"AIME_ACCESS_CODE", WL_N("Numéro de carte Aime"),
     WL_N("Les 20 chiffres de ta carte. Insert pose ta carte Initial D dans le lecteur : ses données sont sur ArcServer (copie dans le "
          "dossier du jeu, cards\\). Sans carte encore, achète-en une dans le jeu : elle sera gardée sous ce numéro."),
     WL_OPTION_TEXT, NULL, 0, 0, "", 1, NULL},
    WL_CARD_READER_OPTIONS,
    {"FREE_PLAY", WL_N("Jeu gratuit"),
     WL_N("Décoché : une partie par pièce. Écrit au lancement dans la mémoire de la borne, là où le menu de test du système le met "
          "(COIN ASSIGNMENTS). La toute première fois, pris au lancement suivant."),
     WL_OPTION_BOOL, NULL, 0, 0, "true", 1, NULL},
    WL_SERVOBOARD_OPTIONS("100"),
};
// ringedge.cpp's
static const WlGameOption g_creditOptions[] = {
    {"FREE_PLAY", WL_N("Jeu gratuit"),
     WL_N("Décoché : une partie par pièce. Le menu de test du jeu n'a pas ce réglage (c'est celui du système de la borne qui l'a)."),
     WL_OPTION_BOOL, NULL, 0, 0, "true", 1, NULL},
};
static const WlGameOption g_ssasrOptions[] = {
    {"FREE_PLAY", WL_N("Jeu gratuit"),
     WL_N("Décoché : une partie par pièce. Le menu de test du jeu n'a pas ce réglage (c'est celui du système de la borne qui l'a)."),
     WL_OPTION_BOOL, NULL, 0, 0, "true", 1, NULL},
    {"CABINET", WL_N("Numéro de la borne (link)"),
     WL_N("Sa place dans le link, chaque borne la sienne ; 0 : trouvée par l'adresse du PC dans LINK (la liste des adresses des bornes, "
          "dans le fichier). Le CABINET ID du menu de test du jeu doit être le même."),
     WL_OPTION_INT, NULL, 0, 8, "0", 1, NULL},
};
static const WlGameOption g_srcOptions[] = {
    {"DRIVE_DIP", WL_N("Puissance de la carte (interrupteurs)"),
     WL_N("Les interrupteurs 1 à 3 de la carte moteur (celle de Sega Rally) : chaque cran ajoute 1 à la puissance de chaque couple (32 "
          "le maximum du volant)."),
     WL_OPTION_INT, NULL, 0, 7, "0", 0, NULL},
    {"PANEL_SPRING", WL_N("Ressort du panneau (%)"),
     WL_N("Le ressort mécanique du volant de la borne, qui le ramène au centre sans le moteur."), WL_OPTION_INT, NULL, 0, 100, "20", 0,
     NULL},
    {"CABINET", WL_N("Numéro de la borne (link)"),
     WL_N("Sa place dans le link, chaque borne la sienne ; 0 : trouvée par l'adresse du PC dans LINK (la liste des adresses des bornes, "
          "dans le fichier). Menu de test du jeu, GAME ASSIGNMENTS : la borne 1 en MAIN (TOTAL NODES : le nombre de bornes), la borne k "
          "en SUB, CAR NUMBER k."),
     WL_OPTION_INT, NULL, 0, 4, "0", 1, NULL},
    {"PALETTE_FIX", WL_N("Palette lue au milieu de ses texels"),
     WL_N("Le shader du jeu lit sa palette (la colour RAM) au bord d'un texel, qu'une carte autre qu'ATI arrondit autrement : "
          "windowsloader le remplace par le même, lisant au milieu du texel."),
     WL_OPTION_BOOL, NULL, 0, 0, "true", 1, NULL},
};
static const WlGameOption g_kodriveOptions[] = {
    {"CABINET", WL_N("Numéro de la borne (link)"),
     WL_N("Sa place dans le link, chaque borne la sienne ; 0 : trouvée par l'adresse du PC dans LINK (la liste des adresses des bornes, "
          "dans le fichier). La borne 1 mène la course."),
     WL_OPTION_INT, NULL, 0, 6, "0", 1, NULL},
};

// segarally3.cpp's
static const WlGameOption g_segarally3Options[] = {
    {"LINK", WL_N("Link entre bornes (LAN)"),
     WL_N("AUTO : les bornes qui lancent le jeu en LAN se trouvent seules sur le réseau et prennent les numéros 1 à 4 libres, dans "
          "n'importe quel ordre et en n'importe quel nombre. Vide ou OFF : la borne seule. Sinon la liste des adresses des bornes "
          "(192.168.1.4, 192.168.1.5), la même sur chacune."),
     WL_OPTION_TEXT, NULL, 0, 0, "", 1, NULL},
    {"CABINET", WL_N("Numéro de la borne (link)"),
     WL_N("Sa place dans le link, chaque borne la sienne ; 0 : trouvée par l'adresse du PC dans LINK (la liste des adresses des bornes, "
          "dans le fichier). Pas avec LINK = AUTO."),
     WL_OPTION_INT, NULL, 0, 4, "0", 1, NULL},
    {"REVO_DIR", WL_N("Dossier de Sega Rally Revo"),
     WL_N("Le dossier de Sega Rally Revo (PC) complet, avec Main_release\\tracks : ses circuits s'ajoutent à la course rapide, choisis par "
          "environnement puis par circuit. Relatif au dossier du jeu (Rally), ou complet. Vide : les circuits de Sega Rally 3 seulement. "
          "Pas en link."),
     WL_OPTION_TEXT, NULL, 0, 0, "", 1, NULL},
};

// stormracer.cpp's
static const WlGameOption g_srgOptions[] = {
    {"CABINET", WL_N("Numéro de la borne (link)"),
     WL_N("Sa place dans le link, chaque borne la sienne ; 0 : trouvée par l'adresse du PC dans LINK (la liste des adresses des bornes, "
          "dans le fichier)."),
     WL_OPTION_INT, NULL, 0, 8, "0", 1, NULL},
};

// unis.cpp's
static const WlGameOption g_crazyrideOptions[] = {
    {"CABINET", WL_N("Numéro de la borne (link)"),
     WL_N("Sa place dans le link, chaque borne la sienne ; 0 : trouvée par l'adresse du PC dans LINK (la liste des adresses des bornes, "
          "dans le fichier)."),
     WL_OPTION_INT, NULL, 0, 8, "0", 1, NULL},
};

// wahlap.cpp's
static const WlGameOption g_stormriderOptions[] = {
    {"CABINET", WL_N("Numéro de la borne (link)"),
     WL_N("Sa place dans le link, chaque borne la sienne ; 0 : trouvée par l'adresse du PC dans LINK (la liste des adresses des bornes, "
          "dans le fichier)."),
     WL_OPTION_INT, NULL, 0, 4, "0", 1, NULL},
};

// taito.cpp's
static const WlOptionChoice g_bg4Cabinets[] = {
    {"STANDARD", WL_N("Standard")},
    {"PRO", WL_N("Pro")},
    {NULL, NULL},
};
static const WlOptionChoice g_bg4Speakers[] = {
    {"CABINET", WL_N("Comme la borne (7.1)")},
    {"STEREO", WL_N("Stéréo")},
    {NULL, NULL},
};
static const WlGameOption g_bg4Options[] = {
    {"CABINET", WL_N("Borne"),
     WL_N("Standard : 4:3, boîte AT ou MT séquentielle. Pro : écran large, embrayage et levier en H (une seconde carte d'E/S). Le jeu "
          "change ses propres réglages au lancement suivant et se ferme une fois : le relancer."),
     WL_OPTION_CHOICE, g_bg4Cabinets, 0, 0, "STANDARD", 1, NULL},
    {"HOLD_GEAR", WL_N("Garder le rapport (borne Pro)"),
     WL_N("Le rapport reste engagé quand le levier en H est lâché, pour un levier dont les positions ne tiennent pas."), WL_OPTION_BOOL, NULL, 0, 0, "false", 1, NULL},
    {"SPEAKERS", WL_N("Haut-parleurs"),
     WL_N("Comme la borne : le jeu joue en 7.1, Windows ramène le son aux haut-parleurs du PC ; sa musique en dépend. Stéréo : "
          "l'ancien réglage, sans la musique."),
     WL_OPTION_CHOICE, g_bg4Speakers, 0, 0, "CABINET", 1, NULL},
    {"NESYS_SERVER", WL_N("Serveur NESYS"),
     WL_N("Adresse[:port] du serveur NESYS (le jeu en ligne), le port 80 par défaut ; 124.146.156.106 par défaut. OFF : le jeu ne "
          "sort pas du PC, NESYS hors ligne."),
     WL_OPTION_TEXT, NULL, 0, 0, "124.146.156.106", 1, NULL},
    // ENTRY_KEY (the key in the reader from the start) is read from the file only: not on the page
    {"KEY_ID", WL_N("Identifiant de la clé NESYS"),
     WL_N("Les 7 lettres ou chiffres de la clé (par exemple AAT1234), lus par le jeu à chaque lecture de la clé ; l'action "
          "« EntryKey » (K par défaut) met la clé ou la retire. Vide : ceux "
          "d'OpenParrot\\KeyId.txt du dossier du jeu (le fichier du KeyManager de NESYS Revival), sinon une clé créée par "
          "windowsloader."),
     WL_OPTION_TEXT, NULL, 0, 0, "", 0, NULL},
};
#define LINK_OPTION(most)                                                                                                                                      \
    {"CABINET", WL_N("Numéro de la borne (link)"),                                                                                                             \
     WL_N("Sa place dans le link, chaque borne la sienne ; 0 : trouvée par l'adresse du PC dans LINK (la liste des adresses des bornes, "                    \
          "dans le fichier)."),                                                                                                                                \
     WL_OPTION_INT, NULL, 0, most, "0", 1, NULL}
static const WlGameOption g_link4Options[] = {LINK_OPTION(4)};
static const WlGameOption g_link2Options[] = {LINK_OPTION(2)};

#define TABLE(id) {#id, g_##id##Options, (int)(sizeof g_##id##Options / sizeof g_##id##Options[0])}
static const struct
{
    const char *id;
    const WlGameOption *options;
    int count;
} g_tables[] = {
    TABLE(swdc),
    TABLE(idz),
    TABLE(idac),
    TABLE(id8),
    TABLE(amauthd),
    TABLE(showdown),
    TABLE(grid),
    TABLE(daytona),
    TABLE(fordracing),
    TABLE(gticlub3),
    TABLE(wmmt5),
    TABLE(wmmt6),
    TABLE(mkdx),
    TABLE(mkdx105),
    TABLE(credit),
    TABLE(ssasr),
    TABLE(src),
    TABLE(kodrive),
    TABLE(segarally3),
    TABLE(srg),
    TABLE(crazyride),
    TABLE(stormrider),
    TABLE(bg4),
    TABLE(link4),
    TABLE(link2),
};

const WlGameOption *wl_game_options_table(const char *id, int *count)
{
    for (int i = 0; id && i < (int)(sizeof g_tables / sizeof g_tables[0]); i++)
        if (!strcmp(g_tables[i].id, id))
        {
            *count = g_tables[i].count;
            return g_tables[i].options;
        }
    *count = 0;
    return NULL;
}

// The modules' choices (wl_game_use_options), by the picker's short name and version: a game's own
// table, or the one of the games alike
const char *wl_game_options_table_of(const char *name, const char *version)
{
    static const struct
    {
        const char *name, *version, *id; // version NULL: any
    } alike[] = {
        // namco.cpp: 1.05 and both 1.06 take its testmode_*.bin's camera and wheel settings
        {"mkdx", "1.05", "mkdx105"},
        {"mkdx", "1.06.35", "mkdx105"},
        {"mkdx", "1.06", "mkdx105"},
        {"mkdx", NULL, "mkdx"},
        // ringedge.cpp: Initial D 6, 7 and 8 the same (their server, their card)
        {"initiald6", NULL, "id8"},
        {"initiald7", NULL, "id8"},
        {"initiald8", NULL, "id8"},
        {"daytona3", NULL, "daytona"},
        {"daytona3nse", NULL, "daytona"},
        {"wmmt5", NULL, "wmmt5"},
        {"wmmt5dxp", NULL, "wmmt5"},
        {"wmmt6", NULL, "wmmt6"},
        // taito.cpp: the links of 2 and 4 cabinets
        {"chasehq2", NULL, "link2"},
        {"d1gp", NULL, "link2"},
        {"wacky", NULL, "link4"},
        {"vlimitr", NULL, "link4"},
    };
    if (!name)
        return NULL;
    for (int i = 0; i < (int)(sizeof alike / sizeof alike[0]); i++)
        if (!strcmp(alike[i].name, name) && (!alike[i].version || (version && !strcmp(alike[i].version, version))))
            return alike[i].id;
    int count;
    return wl_game_options_table(name, &count) ? name : NULL;
}

void wl_game_option_normalize(const WlGameOption *o, const char *read, char *out, int size)
{
    const char *v = read && read[0] ? read : o->def ? o->def : "";
    if (o->type != WL_OPTION_BOOL)
    {
        snprintf(out, size, "%s", v);
        return;
    }
    int on;
    if (!_stricmp(v, "true") || !_stricmp(v, "yes") || !_stricmp(v, "on"))
        on = 1;
    else if (!_stricmp(v, "false") || !_stricmp(v, "no") || !_stricmp(v, "off"))
        on = 0;
    else
    {
        char *end;
        long n = strtol(v, &end, 10);
        on = end == v ? o->def && !_stricmp(o->def, "true") : n != 0;
    }
    snprintf(out, size, "%s", on ? "true" : "false");
}

int wl_game_option_widget(const WlGameOption *o, char *value, const WlOptionChoice *choices)
{
    int changed = 0;
    if (o->type == WL_OPTION_BOOL)
    {
        bool on = !_stricmp(value, "true");
        if (ImGui::Checkbox(wl_tr(o->label), &on))
        {
            snprintf(value, WL_OPTION_VALUE_SIZE, "%s", on ? "true" : "false");
            changed = 1;
        }
    }
    else if (o->type == WL_OPTION_TEXT)
    {
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.6f);
        changed = ImGui::InputText(wl_tr(o->label), value, WL_OPTION_VALUE_SIZE);
    }
    else if (o->type == WL_OPTION_CHOICE)
    {
        if (!choices)
            choices = o->choices;
        const char *shown = value; // a value not in the list (a camera of another PC): as it is
        for (const WlOptionChoice *c = choices; c && c->value; c++)
            if (!_stricmp(c->value, value))
                shown = wl_tr(c->label);
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.45f);
        if (ImGui::BeginCombo(wl_tr(o->label), shown))
        {
            for (const WlOptionChoice *c = choices; c && c->value; c++)
                if (ImGui::Selectable(wl_tr(c->label), !_stricmp(c->value, value)))
                {
                    snprintf(value, WL_OPTION_VALUE_SIZE, "%s", c->value);
                    changed = 1;
                }
            ImGui::EndCombo();
        }
    }
    else
    {
        int n = atoi(value);
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.45f);
        if (ImGui::SliderInt(wl_tr(o->label), &n, o->min, o->max))
        {
            snprintf(value, WL_OPTION_VALUE_SIZE, "%d", n);
            changed = 1;
        }
    }
    return changed;
}
