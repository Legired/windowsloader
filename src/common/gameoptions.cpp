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
         "posée sur un vrai lecteur du PC : PC/SC (ACR122U, Sony RC-S300 ou RC-S380...), une carte PN532 sur un port série, un "
         "lecteur Aime de Sega (ou Arduino) sur un port série, ou un AIC Pico (lecteur Raspberry Pi Pico de whowechina). Pris au "
         "prochain lancement.");
const char g_wlNfcDeviceLabel[] = WL_N("Nom du lecteur ou port série");
const char g_wlNfcDeviceHelp[] =
    WL_N("PC/SC : une partie du nom du lecteur (ACR122), vide pour le premier trouvé. PN532 et lecteur Sega : son port, COM5 (COM5:38400 "
         "pour une autre vitesse que 115200). AIC Pico : vide pour trouver tout seul son port « AIC Pico AIME Port », ou ce port. Pris "
         "au prochain lancement.");
const WlOptionChoice g_wlNfcChoices[] = {
    {"EMULATED", WL_N("Carte émulée (Insert)")},
    {"PCSC", WL_N("Vrai lecteur PC/SC")},
    {"PN532", WL_N("Vrai lecteur PN532 (port série)")},
    {"SEGA", WL_N("Vrai lecteur Aime de Sega (port série)")},
    {"PICO", WL_N("Vrai lecteur AIC Pico (USB)")},
    {NULL, NULL},
};

// The screen told to a game that refuses a small one (src/hook/vscreen.cpp, vscreen.h)
static const char g_vscreenLabel[] = WL_N("Écran annoncé au jeu");
static const char g_vscreenHelp[] =
    WL_N("La taille d'écran que le jeu croit avoir, pour un écran plus petit qu'il ne l'accepte (un CRT en 512x384 ou 1024x384 : « The current "
         "resolution is too low »). AUTO : sa taille minimale, seulement quand l'écran est plus petit ; une taille (1280x720) : toujours "
         "elle ; OFF : l'écran réel. Son image est mise ensuite sur l'écran réel selon les réglages d'affichage.");
// The cabinet's keychip (src/hook/keychip.cpp), beside the card number of the games with an online server
static const char g_keychipLabel[] = WL_N("Keychip de la borne");
static const char g_keychipHelp[] =
    WL_N("Celui que ton serveur a donné à cette borne : 11 caractères (A69E01K0427), ou 16 avec le tiret (A69E-01K04270000). "
         "Le même pour tous les jeux qui lisent ce fichier de réglages. Vide : celui d'origine du jeu. Pris au prochain lancement.");
#define KEYCHIP_OPTION {"KEYCHIP", g_keychipLabel, g_keychipHelp, WL_OPTION_TEXT, NULL, 0, 0, "", 1, NULL}

// rtprofiles.cpp's: the Raw Thrills profiles opened by an Aime card
static const char g_aimeCodeHelp[] =
    WL_N("Les 20 chiffres de ta carte virtuelle. Insert (ou P1_Card) la pose sur le lecteur : quand le jeu laisse le joueur se "
         "connecter, il ouvre ou crée le profil de la carte sans taper son code PIN. Un numéro différent = un autre profil.");
static const char g_arcserverHelp[] =
    WL_N("hôte:port d'ArcServer, qui garde les profils sous le numéro de la carte : retrouvés sur toutes les bornes. Vide : les "
         "profils restent sur ce PC. Pris au prochain lancement.");

#define VSCREEN_OPTION {"VIRTUAL_DISPLAY", g_vscreenLabel, g_vscreenHelp, WL_OPTION_TEXT, NULL, 0, 0, "AUTO", 1, NULL}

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
// game's own gain in percent, its default given with each game (0: automatic)
static const char g_sbFullLabel[] = WL_N("Carte moteur à pleine force");
static const char g_sbFullHelp[] = WL_N("Coché : la carte moteur émulée donne toute sa force, quel que soit le plafond que le jeu lui "
                                        "règle (la moitié sur une vraie borne récente, trop peu pour une carte Model 2/3 par "
                                        "BackForceFeeder ou un volant du commerce). Décoché : comme njz3. Pris au prochain lancement.");
static const char g_sbGainLabel[] = WL_N("Force du volant (couple et vibrations)");
static const char g_sbGainHelp[] = WL_N("La force du couple et des vibrations de la carte moteur pour ce jeu, en %, avant les gains de "
                                        "[ForceFeedback] et la Force de controls.ini (le ressort et l'amortissement ne suivent pas "
                                        "ce pourcentage). 0 (Automatique, ou AUTO dans le fichier) : 100 %, et la réduction que le jeu demande "
                                        "à la carte est compensée, ressort et amortissement compris ; comme 100 à pleine force. Le journal note le couple le plus fort que le jeu demande. Pris au prochain lancement.");
static const WlOptionChoice g_sbGainAuto[] = {{"0", WL_N("Automatique")}, {NULL, NULL}};
#define WL_SERVOBOARD_OPTIONS(gain)                                                                \
    {"FFB_FULL", g_sbFullLabel, g_sbFullHelp, WL_OPTION_BOOL, NULL, 0, 0, "true", 1, NULL, NULL},  \
    {"FFB_GAIN", g_sbGainLabel, g_sbGainHelp, WL_OPTION_INT, g_sbGainAuto, 0, 400, gain, 1, NULL, NULL}

static const WlGameOption g_swdcOptions[] = {
    {"CABINET", WL_N("Type de borne"),
     WL_N("Cabinet : la borne complète, avec son tableau de bord (les boutons du volant, la vitesse) et sa carte LED, et leurs sorties "
          "réseau. MiniCabinet : la petite borne, comme sous TeknoParrot, sans eux. Pris au prochain lancement du jeu."),
     WL_OPTION_CHOICE, g_swdcCabinets, 0, 0, "CABINET", 1, NULL},
    {"LANGUAGE", WL_N("Langue des messages d'amdaemon"),
     WL_N("Les écrans d'erreur et d'avertissement de la plateforme (Error 4103...). Les textes du jeu restent en japonais."),
     WL_OPTION_CHOICE, g_allsLanguages, 0, 0, "ENGLISH", 1, NULL},
    {"TITLE_SERVER", WL_N("Serveur titre"),
     WL_N("LOCAL : ABaaS dans windowsloader. ARTEMIS : le jeu, ALL.Net et les cartes Aime passent par ton serveur "
          "(hôte et port ci-dessous, Aimedb :22345). Pris au prochain lancement."),
     WL_OPTION_CHOICE, g_titleServers, 0, 0, "ARTEMIS", 1, NULL},
    {"TITLE_HOST", WL_N("Hôte du serveur"),
     WL_N("IP ou nom d'hôte d'Artemis (sans http:// ni port). Exemple : 192.168.1.10 ou mon-serveur.fr. Vide : le jeu reste hors ligne. Pris au prochain lancement."),
     WL_OPTION_TEXT, NULL, 0, 0, "", 1, NULL},
    {"TITLE_PORT", WL_N("Port du serveur"),
     WL_N("Port HTTP du titre ABaaS, 80 en général. Pris au prochain lancement."),
     WL_OPTION_TEXT, NULL, 0, 0, "80", 1, NULL},
    {"AIME_ACCESS_CODE", WL_N("Numéro de carte Aime"),
     WL_N("Les 20 chiffres de ta carte virtuelle. Insert (ou P1_Card) la pose sur le lecteur. Un numéro différent = un autre compte."),
     WL_OPTION_TEXT, NULL, 0, 0, "", 0, NULL},
    KEYCHIP_OPTION,
    WL_CARD_READER_OPTIONS,
    {"FREE_PLAY", WL_N("Jeu gratuit"),
     WL_N("Décoché : une partie par pièce. Écrit au lancement dans la mémoire de la borne, là où le menu de test du système le met "
          "(COIN ASSIGNMENTS). La toute première fois, pris au lancement suivant."),
     WL_OPTION_BOOL, NULL, 0, 0, "true", 1, NULL},
    WL_SERVOBOARD_OPTIONS("100"),
    {"LINK", WL_N("Link en LAN (adresses des PC)"),
     WL_N("AUTO : les bornes qui lancent le jeu se trouvent seules sur le réseau ; la première lancée est la principale. Sinon les "
          "adresses réelles des PC des bornes, la principale d'abord, la même ligne sur chacun : 192.168.10.118,192.168.10.119. "
          "Vide : la borne reste seule. Pris au prochain lancement."),
     WL_OPTION_TEXT, NULL, 0, 0, "", 1, NULL},
    VSCREEN_OPTION,
};

// Initial D's battle in the shop (Initial D 6, 7, 8, Zero, THE ARCADE): the PCs of the cabinets, the
// same line on each, and this one's number, which is its seat (link.cpp; ringedge.cpp and alls.cpp).
// The labels outside the macro: scripts/lang_update.py skips the preprocessor's lines
static const char g_idLinkLabel[] = WL_N("Combat en magasin (adresses des PC)");
static const char g_idCabinetLabel[] = WL_N("Numéro de la borne (siège)");
#define ID_LINK_OPTIONS(linkHelp, cabinetHelp)                                                    \
    {"LINK", g_idLinkLabel, linkHelp, WL_OPTION_TEXT, NULL, 0, 0, "", 1, NULL},                   \
    {                                                                                             \
        "CABINET", g_idCabinetLabel, cabinetHelp, WL_OPTION_INT, NULL, 0, 8, "0", 1, NULL         \
    }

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
     WL_N("IP ou nom d'hôte du serveur (sans http:// ni port). Exemple : 192.168.1.10 ou mon-serveur.fr. Vide : le jeu reste hors ligne. Pris au prochain lancement."),
     WL_OPTION_TEXT, NULL, 0, 0, "", 1, NULL},
    {"TITLE_PORT", WL_N("Port du serveur"), WL_N("Port HTTP d'ALL.Net sur ce serveur, 80 en général. Pris au prochain lancement."),
     WL_OPTION_TEXT, NULL, 0, 0, "80", 1, NULL},
    {"AIME_ACCESS_CODE", WL_N("Numéro de carte Aime"),
     WL_N("Les 20 chiffres de ta carte virtuelle. Insert (ou P1_Card) la pose sur le lecteur. Un numéro différent = un autre profil."),
     WL_OPTION_TEXT, NULL, 0, 0, "", 0, NULL},
    KEYCHIP_OPTION,
    WL_CARD_READER_OPTIONS,
    {"FREE_PLAY", WL_N("Jeu gratuit"),
     WL_N("Décoché : une partie par pièce. Écrit au lancement dans la mémoire de la borne, là où le menu de test du système le met "
          "(COIN ASSIGNMENTS). La toute première fois, pris au lancement suivant."),
     WL_OPTION_BOOL, NULL, 0, 0, "true", 1, NULL},
    WL_SERVOBOARD_OPTIONS("100"),
    ID_LINK_OPTIONS(WL_N("Les adresses réelles des PC des bornes, la borne 1 d'abord (elle garde le server box du magasin), la même "
                         "ligne sur chacun : 192.168.1.21,192.168.1.22. Vide : la borne reste seule. Pas AUTO pour ce jeu. Pris au "
                         "prochain lancement."),
                    WL_N("Sa place dans LINK ; 0 : trouvée par l'adresse du PC dans LINK. Le SEAT NUMBER du menu de test du jeu doit "
                         "être le même. Pris au prochain lancement.")),
};

// Initial D THE ARCADE's: the game's language, its cabinet (the DIP switches), its server, its card,
// its motor's effects and, as a fallback, its IndRun.dll's patches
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
     WL_N("IP ou nom d'hôte du serveur (sans http:// ni port). Exemple : 192.168.1.10 ou mon-serveur.fr. Vide : le jeu reste hors ligne. Pris au prochain lancement."),
     WL_OPTION_TEXT, NULL, 0, 0, "", 1, NULL},
    {"TITLE_PORT", WL_N("Port du serveur"), WL_N("Port HTTP d'ALL.Net sur ce serveur, 80 en général. Pris au prochain lancement."),
     WL_OPTION_TEXT, NULL, 0, 0, "80", 1, NULL},
    {"AIME_ACCESS_CODE", WL_N("Numéro de carte Aime"),
     WL_N("Les 20 chiffres de ta carte virtuelle. Insert (ou P1_Card) la pose sur le lecteur. Un numéro différent = un autre profil."),
     WL_OPTION_TEXT, NULL, 0, 0, "", 0, NULL},
    KEYCHIP_OPTION,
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
    {"INDRUN_PATCH", WL_N("Patchs d'IndRun.dll (repli)"),
     WL_N("Seulement si ta version ne passe pas sans patchs : le fichier de patchs de segatools (indrun-321.txt...), "
          "dans le dossier AMDaemon ou avec son chemin complet. Vide : aucun patch. Pris au prochain lancement."),
     WL_OPTION_TEXT, NULL, 0, 0, "", 1, NULL},
    ID_LINK_OPTIONS(WL_N("Les adresses réelles des PC des bornes, la borne 1 d'abord, la même ligne sur chacun : "
                         "192.168.1.21,192.168.1.22. AUTO : les bornes se trouvent seules sur le réseau. Vide : la borne reste seule. "
                         "Pris au prochain lancement."),
                    WL_N("Sa place dans LINK ; 0 : trouvée par l'adresse du PC dans LINK. Siège laissé sur Seul : le siège est ce "
                         "numéro (1 à 4). Pris au prochain lancement.")),
};
// codemasters.cpp's
static const WlGameOption g_showdownOptions[] = {
    {"CABINET", WL_N("Numéro de la borne (link)"),
     WL_N("Sa place dans le link, chaque borne la sienne ; 0 : trouvée par l'adresse du PC dans LINK (la liste des adresses des bornes, "
          "dans le fichier)."),
     WL_OPTION_INT, NULL, 0, 8, "0", 1, NULL},
    {"FFB_DAMPER", WL_N("Amortisseur du volant (%)"),
     WL_N("Un amortisseur joué par le volant lui-même, contre sa vitesse : le volant d'une borne, lourd, ne se balance pas sous le "
          "ressort raide du jeu ; un volant rapide, si. 0 : aucun."),
     WL_OPTION_INT, NULL, 0, 100, "100", 0, NULL},
    {"FFB_STRENGTH", WL_N("Force du jeu (%)"),
     WL_N("La force que le jeu envoie, réduite ou renforcée : son ressort de centrage est raide, un moteur fort pour son volant le "
          "fait osciller."),
     WL_OPTION_INT, NULL, 0, 200, "70", 0, NULL},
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
    {"FFB_STRENGTH", WL_N("Force du jeu (%)"),
     WL_N("La force que le jeu envoie, réduite ou renforcée : son ressort de centrage est raide, un moteur fort pour son volant le "
          "fait osciller."),
     WL_OPTION_INT, NULL, 0, 200, "100", 0, NULL},
    {"FFB_DAMPER", WL_N("Amortisseur du volant (%)"),
     WL_N("Un amortisseur joué par le volant lui-même, contre sa vitesse : le volant d'une borne, lourd, ne se balance pas sous le "
          "ressort raide du jeu ; un volant rapide, si. 0 : aucun."),
     WL_OPTION_INT, NULL, 0, 100, "50", 0, NULL},
};

// konami.cpp's
static const WlGameOption g_gticlub3Options[] = {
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
          "Vide ou OFF : la borne reste seule. AUTO : les bornes qui lancent le jeu se trouvent sur le réseau, la première lancée "      \
          "est la 1. Chaque PC trouve sa place par son adresse. Pris au prochain lancement."),                                          \
     WL_OPTION_TEXT, NULL, 0, 0, "", 1, NULL}

// The large 3D textures in the 32-bit game's memory (d3d11hook.cpp's wl_d3dx10_small_textures)
static const WlOptionChoice g_mkdxTextureChoices[] = {
    {"AUTO", WL_N("Auto (réduites sur une puce graphique intégrée)")},
    {"SMALL", WL_N("Toujours réduites")},
    {"FULL", WL_N("Toujours entières")},
    {NULL, NULL},
};
// Their texts out of the macro: scripts/lang_update.py does not read the #define lines
static const char g_mkdxTexturesLabel[] = WL_N("Textures des circuits");
static const char g_mkdxTexturesHelp[] =
    WL_N("Sur une puce graphique intégrée (Intel, AMD), les textures prennent la mémoire du jeu, limitée à 4 Go : il peut s'arrêter "
         "au chargement d'une course. Réduites : les grandes textures en 3D à la moitié de leur taille, un peu moins nettes de près ; "
         "les menus ne changent pas. Pris au prochain lancement.");
#define MKDX_TEXTURES_OPTION \
    {"TEXTURES", g_mkdxTexturesLabel, g_mkdxTexturesHelp, WL_OPTION_CHOICE, g_mkdxTextureChoices, 0, 0, "AUTO", 1, NULL}

static const WlGameOption g_mkdxOptions[] = {
    MKDX_CABINET_OPTION,
    MKDX_LINK_OPTION,
    MKDX_TEXTURES_OPTION,
    MKDX_AUTH_OPTION,
    MKDX_CARD_OPTIONS,
    KEYCHIP_OPTION,
    WL_CARD_READER_OPTIONS,
    WL_CAMERA_OPTIONS,
};


// namco.cpp's Wangan Midnight 5 and 5 DX+: the link's cabinets as Mario Kart DX's (LINK = AUTO too,
// read by wangan_link)
#define WMMT_LINK_OPTIONS                                                                                                               \
    {"HOLD_GEAR", WL_N("Garder le rapport"),                                                                                            \
     WL_N("Le rapport reste engagé quand le levier en H est lâché, pour un levier dont les positions ne tiennent pas."), WL_OPTION_BOOL, \
     NULL, 0, 0, "false", 0, NULL},                                                                                                     \
    {"CABINET", WL_N("Numéro de la borne (link)"),                                                                                      \
     WL_N("Sa place dans le link, chaque borne la sienne ; 0 : trouvée par l'adresse du PC dans LINK (la liste des adresses des bornes, " \
          "dans le fichier)."),                                                                                                         \
     WL_OPTION_INT, NULL, 0, 8, "0", 1, NULL},                                                                                          \
    MKDX_LINK_OPTION

static const WlGameOption g_wmmt5Options[] = {
    WMMT_LINK_OPTIONS,
};

// Wangan Midnight 6: Wangan 5's, and its Banapass reader (bngrw.dll, as Mario Kart DX 1.18's): the
// emulated card or a real one (nfcreader.h)
static const WlGameOption g_wmmt6Options[] = {
    WMMT_LINK_OPTIONS,
    MKDX_AUTH_OPTION, // online: AMAuthd (AMCUS) and the game server, ArcServer's Wangan module
    MKDX_CARD_OPTIONS,
    KEYCHIP_OPTION,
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
    MKDX_TEXTURES_OPTION,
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

static const char g_id8ServerLabel[] = WL_N("Serveur");
static const char g_id8ServerHelp[] =
    WL_N("LOCAL : la borne reste hors ligne (pas de server box). ARTEMIS : la borne trouve sa server box et ses serveurs sur ton serveur "
         "(hôte ci-dessous). Pris au prochain lancement.");
static const char g_id8HostLabel[] = WL_N("Hôte du serveur");
static const char g_id8HostHelp[] =
    WL_N("IP ou nom d'hôte d'ArcServer (sans http:// ni port). Exemple : 192.168.1.10 ou mon-serveur.fr. Vide : la borne reste hors ligne. Pris au prochain lancement.");
static const char g_id8PortLabel[] = WL_N("Port du serveur");
static const char g_id8PortHelp[] =
    WL_N("Port HTTP d'ArcServer (8088 en swap, derrière le proxy ; 80 si Nginx route déjà). Pris au prochain lancement.");
static const char g_id8AimeLabel[] = WL_N("Numéro de carte Aime");
static const char g_id8AimeHelp[] =
    WL_N("Les 20 chiffres de ta carte. Insert pose ta carte Initial D dans le lecteur : ses données sont sur ArcServer (copie dans le "
         "dossier du jeu, cards\\). Vide : pas de carte, on joue en invité (Insert ne fait rien) ; une carte achetée dans le jeu "
         "reçoit alors un numéro à elle, écrit ici.");
static const char g_id8FreePlayLabel[] = WL_N("Jeu gratuit");
static const char g_id8FreePlayHelp[] =
    WL_N("Décoché : une partie par pièce. Écrit au lancement dans la mémoire de la borne, là où le menu de test du système le met "
         "(COIN ASSIGNMENTS). La toute première fois, pris au lancement suivant.");
static const char g_id8LinkHelp[] =
    WL_N("Les adresses réelles des PC des bornes, la borne 1 d'abord, la même ligne sur chacun : "
         "192.168.1.21,192.168.1.22. Chaque borne a alors sa carte réseau (192.168.1.11, .12...) et parle aux autres ; "
         "la server box reste sur le serveur (hôte ci-dessus). AUTO : les bornes se trouvent seules. Vide : la borne "
         "reste seule. Pris au prochain lancement.");
static const char g_id8CabinetHelp[] =
    WL_N("Sa place dans LINK ; 0 : trouvée par l'adresse du PC dans LINK. Les bornes 1 et 2 sont réglées seules en "
         "paire A, sièges 1 et 2 (sur une sauvegarde neuve, au deuxième lancement). Pris au prochain lancement.");
static const char g_idWheelLabel[] = WL_N("Démarrage rapide du volant");
static const char g_idWheelHelp[] =
    WL_N("Coché : le démarrage du volant, fait pour le moteur d'une vraie borne, est raccourci avec la carte du volant émulée. "
         "Décoché : la séquence d'origine, à garder quand la carte émulée commande un vrai moteur. "
         "Pris au prochain lancement.");
// Initial D 6, 7 and 8 the same: their server, their card and their wheel
#define ID_COMMON_OPTIONS                                                                                          \
    {"TITLE_SERVER", g_id8ServerLabel, g_id8ServerHelp, WL_OPTION_CHOICE, g_id8Servers, 0, 0, "ARTEMIS", 1, NULL}, \
    {"TITLE_HOST", g_id8HostLabel, g_id8HostHelp, WL_OPTION_TEXT, NULL, 0, 0, "", 1, NULL},                        \
    {"TITLE_PORT", g_id8PortLabel, g_id8PortHelp, WL_OPTION_TEXT, NULL, 0, 0, "8088", 1, NULL},                    \
    {"AIME_ACCESS_CODE", g_id8AimeLabel, g_id8AimeHelp, WL_OPTION_TEXT, NULL, 0, 0, "", 1, NULL},                  \
    KEYCHIP_OPTION,                                                                                                \
    WL_CARD_READER_OPTIONS,                                                                                        \
    {"FREE_PLAY", g_id8FreePlayLabel, g_id8FreePlayHelp, WL_OPTION_BOOL, NULL, 0, 0, "true", 1, NULL},             \
    WL_SERVOBOARD_OPTIONS("100"), \
    {"WHEEL_FAST_START", g_idWheelLabel, g_idWheelHelp, WL_OPTION_BOOL, NULL, 0, 0, "false", 1, NULL}

static const WlGameOption g_id67Options[] = {
    ID_COMMON_OPTIONS,
    ID_LINK_OPTIONS(g_id8LinkHelp, g_id8CabinetHelp),
};

static const WlGameOption g_id8Options[] = {
    {"FREE_PLAY_DCOIN", WL_N("D coin et tampons en jeu gratuit"),
     WL_N("Initial D 8 Infinity seulement, sans effet sur Initial D 6 et 7. Coché : en jeu gratuit, le jeu garde l'achat de D coin (Factory, réglages de la voiture : l'offre est donnée sans "
          "crédit) et la carte à tampons, que le jeu d'origine retire en jeu gratuit. Décoché : le jeu tel quel. Pris au prochain "
          "lancement."),
     WL_OPTION_BOOL, NULL, 0, 0, "false", 1, NULL},
    ID_COMMON_OPTIONS,
    // initiald8ffb.cpp's physics force feedback, as g_rtcardOptions'
    {"FFB_PHYSICS", WL_N("Retour de force physique"),
     WL_N("Ajoute à la force du jeu des effets lus sur la voiture en course : le poids du volant, l'adhérence, le contre-braquage en "
          "glisse, le sol sous chaque roue, les caniveaux, le moteur, les passages de vitesse et les chocs."),
     WL_OPTION_BOOL, NULL, 0, 0, "false", 0, NULL},
    {"FFB_PHYSICS_STEERING", WL_N("Poids du volant (%)"),
     WL_N("Le ressort et l'amortisseur du volant, plus durs avec la vitesse, en virage et au freinage, plus légers quand l'avant glisse."),
     WL_OPTION_INT, NULL, 0, 200, "100", 0, NULL},
    {"FFB_PHYSICS_DRIFT", WL_N("Glisse (%)"),
     WL_N("Le volant tiré vers le contre-braquage quand la voiture glisse, le crissement des pneus, les roues qui patinent, les gros freinages."),
     WL_OPTION_INT, NULL, 0, 200, "100", 0, NULL},
    {"FFB_PHYSICS_ROAD", WL_N("Route (%)"),
     WL_N("Le grain de l'asphalte, l'herbe, les feuilles, le caniveau et les bandes de ralentissement sous les roues."), WL_OPTION_INT, NULL, 0,
     200, "100", 0, NULL},
    {"FFB_PHYSICS_ENGINE", WL_N("Moteur (%)"),
     WL_N("Les vibrations du moteur (plus fortes à l'arrêt au départ), le rupteur, les passages de vitesse, le turbo et les retours de flamme."),
     WL_OPTION_INT, NULL, 0, 200, "100", 0, NULL},
    {"FFB_PHYSICS_KERBS", WL_N("Bordures et bosses (%)"),
     WL_N("Le bord et les plaques du caniveau, une roue qui y tombe, les joints de la route, les atterrissages."), WL_OPTION_INT, NULL, 0, 200,
     "100", 0, NULL},
    {"FFB_PHYSICS_IMPACTS", WL_N("Chocs (%)"),
     WL_N("Les murs, les glissières et les voitures touchés, de leur côté et selon leur force ; le frottement le long d'un mur."),
     WL_OPTION_INT, NULL, 0, 200, "100", 0, NULL},
    {"FFB_PHYSICS_GAME", WL_N("Force du jeu (%)"), WL_N("La force que le jeu envoie lui-même au volant, gardée avec ces effets."),
     WL_OPTION_INT, NULL, 0, 200, "100", 0, NULL},
    ID_LINK_OPTIONS(g_id8LinkHelp, g_id8CabinetHelp),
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
    WL_SERVOBOARD_OPTIONS("100"),
    {"CABINET", WL_N("Numéro de la borne (link)"),
     WL_N("Sa place dans le link, chaque borne la sienne ; 0 : trouvée par l'adresse du PC dans LINK (la liste des adresses des bornes, "
          "dans le fichier). Le CABINET ID du menu de test du jeu doit être le même."),
     WL_OPTION_INT, NULL, 0, 8, "0", 1, NULL},
    VSCREEN_OPTION,
};
static const WlGameOption g_srcOptions[] = {
    {"DRIVE_DIP", WL_N("Puissance de la carte (interrupteurs)"),
     WL_N("Les interrupteurs de la carte moteur : chaque cran ajoute 4 à la puissance des effets."), WL_OPTION_INT, NULL, 0, 7, "4", 0,
     NULL},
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
    WL_SERVOBOARD_OPTIONS("100"),
    {"CABINET", WL_N("Numéro de la borne (link)"),
     WL_N("Sa place dans le link, chaque borne la sienne ; 0 : trouvée par l'adresse du PC dans LINK (la liste des adresses des bornes, "
          "dans le fichier). La borne 1 mène la course."),
     WL_OPTION_INT, NULL, 0, 6, "0", 1, NULL},
};

// segarally3.cpp's
static const WlOptionChoice g_sr3ChaseCams[] = {
    {"OFF", WL_N("Celle du jeu")}, {"DAYTONA", WL_N("Daytona")}, {"CHASE", WL_N("Poursuite")},
    {"CHASE_FAR", WL_N("Poursuite éloignée")}, {"DRONE", WL_N("Drone")}, {NULL, NULL},
};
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
          "En link, toutes les bornes doivent avoir les mêmes circuits."),
     WL_OPTION_TEXT, NULL, 0, 0, "", 1, NULL},
    {"CHASE_CAM", WL_N("Caméra de poursuite"),
     WL_N("Les réglages de la caméra derrière la voiture (d'après SR3CamLab, de Ninja Dynamics) : elle suit la trajectoire de la voiture "
          "plutôt que son capot, avec sa distance, sa hauteur et son champ de vision. Celle du jeu : inchangée. La caméra éloignée "
          "prend les mêmes réglages, plus loin et plus haut."),
     WL_OPTION_CHOICE, g_sr3ChaseCams, 0, 0, "OFF", 0, NULL},
    {"HIDDEN_CAMERAS", WL_N("Caméras cachées"),
     WL_N("Le bouton de changement de vue passe aussi par les caméras du jeu absentes de la version arcade : poursuite éloignée, cockpit (côté passager, "
          "comme le jeu la place), place du pilote, roue. Leur nom s'affiche à chaque changement."),
     WL_OPTION_BOOL, NULL, 0, 0, "false", 0, NULL},
    {"FFB_DAMPER", WL_N("Amortisseur du volant (%)"),
     WL_N("Un amortisseur joué par le volant lui-même, contre sa vitesse : un volant plus lourd à tourner. 0 : aucun."), WL_OPTION_INT,
     NULL, 0, 100, "25", 0, NULL},
};

// stormracer.cpp's
static const WlGameOption g_srgOptions[] = {
    {"CABINET", WL_N("Numéro de la borne (link)"),
     WL_N("Sa place dans le link, chaque borne la sienne ; 0 : trouvée par l'adresse du PC dans LINK (la liste des adresses des bornes, "
          "dans le fichier)."),
     WL_OPTION_INT, NULL, 0, 8, "0", 1, NULL},
    VSCREEN_OPTION,
};

#define LINK_OPTION(most)                                                                                                                                      \
    {"CABINET", WL_N("Numéro de la borne (link)"),                                                                                                             \
     WL_N("Sa place dans le link, chaque borne la sienne ; 0 : trouvée par l'adresse du PC dans LINK (la liste des adresses des bornes, "                    \
          "dans le fichier)."),                                                                                                                                \
     WL_OPTION_INT, NULL, 0, most, "0", 1, NULL}
// unis.cpp's
// Its 2D screens (the game card, the vehicle choice) are drawn for 1360x768: on a larger screen,
// told as it is, they fill only a corner of the picture (71% of it at 1920). Always 1360x768
static const WlGameOption g_crazyspeedOptions[] = {
    {"VIRTUAL_DISPLAY", g_vscreenLabel, g_vscreenHelp, WL_OPTION_TEXT, NULL, 0, 0, "1360x768", 1, NULL},
    {"FFB_CENTERING", WL_N("Ressort de centrage (%)"),
     WL_N("Un ressort joué par le volant lui-même, qui le ramène au centre ; le jeu n'en a pas. 0 : aucun."), WL_OPTION_INT, NULL, 0, 100,
     "50", 0, NULL},
    {"FFB_DAMPER", WL_N("Amortisseur du volant (%)"),
     WL_N("Un amortisseur joué par le volant lui-même, contre sa vitesse : à monter si le ressort fait osciller le volant. 0 : aucun."),
     WL_OPTION_INT, NULL, 0, 100, "0", 0, NULL},
    LINK_OPTION(8),
};
static const WlGameOption g_crazyrideOptions[] = {
    {"CABINET", WL_N("Numéro de la borne (link)"),
     WL_N("Sa place dans le link, chaque borne la sienne ; 0 : trouvée par l'adresse du PC dans LINK (la liste des adresses des bornes, "
          "dans le fichier)."),
     WL_OPTION_INT, NULL, 0, 8, "0", 1, NULL},
    VSCREEN_OPTION,
};

// roadfighters3d.cpp's
static const WlOptionChoice g_rf3dViews[] = {
    {"2D", WL_N("2D")},
    {"3D", WL_N("3D (écran polarisé)")},
    {NULL, NULL},
};
static const WlGameOption g_rf3dOptions[] = {
    {"VIEW", WL_N("Vue au lancement"),
     WL_N("2D : l'image nette d'un écran ordinaire. 3D : les deux vues entrelacées ligne par ligne, pour l'écran polarisé de la borne "
          "et ses lunettes. Le bouton 2D/3D change la vue pendant la partie, jusqu'au lancement suivant."),
     WL_OPTION_CHOICE, g_rf3dViews, 0, 0, "2D", 1, NULL},
    LINK_OPTION(4),
};

// rawthrills.cpp's
// Its attract, its menus and its scores are drawn for 1360x768 (its -r 1360x768): on a larger
// screen, told as it is, they fill only a corner (the race the whole picture). Always 1360x768
static const WlGameOption g_dirtydrivinOptions[] = {
    {"VIRTUAL_DISPLAY", g_vscreenLabel, g_vscreenHelp, WL_OPTION_TEXT, NULL, 0, 0, "1360x768", 1, NULL},
    {"AUTO_GAS", WL_N("Accélération automatique"),
     WL_N("Coché, le camion roule seul après 10 s sans accélérer, comme sur la borne (ses réglages Auto Gas, au menu de service). "
          "Décoché, il ne roule que si l'on accélère."),
     WL_OPTION_BOOL, NULL, 0, 0, "false", 0, NULL},
    {"FFB_RUMBLE", WL_N("Vibrations (%)"), WL_N("Les vibrations du jeu dans le volant, réduites ou renforcées. La force n'en dépend pas."),
     WL_OPTION_INT, NULL, 0, 200, "100", 0, NULL},
    {"LINK", WL_N("Link entre bornes (LAN)"),
     WL_N("AUTO : les bornes qui lancent le jeu en LAN se trouvent seules sur le réseau et prennent les numéros 1 à 8 libres, son "
          "Network.MachineId, dans n'importe quel ordre et en n'importe quel nombre. Vide ou OFF : la borne seule, son réseau coupé. "
          "Sinon la liste des adresses des bornes (192.168.1.4, 192.168.1.5), la même sur chacune."),
     WL_OPTION_TEXT, NULL, 0, 0, "", 1, NULL},
    LINK_OPTION(8),
    {"AIME_ACCESS_CODE", WL_N("Numéro de carte Aime"), g_aimeCodeHelp, WL_OPTION_TEXT, NULL, 0, 0, "", 0, NULL},
    KEYCHIP_OPTION,
    WL_CARD_READER_OPTIONS,
    {"ARCSERVER", WL_N("Serveur des profils (ArcServer)"), g_arcserverHelp, WL_OPTION_TEXT, NULL, 0, 0, "", 1, NULL},
};

// globalvr.cpp's: NASCAR's race started alone, its track and car (when its command line has none)
static const WlGameOption g_nascarOptions[] = {
    {"TRACK", WL_N("Circuit"),
     WL_N("Le circuit de la course (-track), un dossier de GameData\\Tracks : daytona, talladega, bristol, atlanta, phoenix, richmond, "
          "dover, michigan, texas, indianapolis, infineon, watkinsglen..."),
     WL_OPTION_TEXT, NULL, 0, 0, "daytona", 1, NULL},
    {"CAR", WL_N("Voiture"), WL_N("Le numéro de la voiture (-car)."), WL_OPTION_TEXT, NULL, 0, 0, "20", 1, NULL},
    {"PICK_TRACK", WL_N("Choix du circuit"),
     WL_N("Avant chaque course, un écran de windowsloader fait choisir le circuit (volant ou levier, Start), comme le menu de la borne ; "
          "Circuit est celui choisi au départ."),
     WL_OPTION_BOOL, NULL, 0, 0, "true", 1, NULL},
    {"PICK_TIMEOUT", WL_N("Délai du choix du circuit"),
     WL_N("Secondes après lesquelles le circuit sélectionné est pris sans Start ; 0 attend."), WL_OPTION_INT, NULL, 0, 300, "0", 1, NULL},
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
    // A real card on the PC's reader is a key (taito.cpp's bg4_card_thread), its key kept on ArcServer
    WL_CARD_READER_OPTIONS,
    KEYCHIP_OPTION,
    {"ARCSERVER", WL_N("Serveur des profils (ArcServer)"),
     WL_N("hôte:port d'ArcServer, qui garde les profils sous le numéro de la carte : retrouvés sur toutes les bornes. Vide : les "
          "profils restent sur ce PC. Pris au prochain lancement."),
     WL_OPTION_TEXT, NULL, 0, 0, "", 1, NULL},
};
static const WlGameOption g_link4Options[] = {LINK_OPTION(4)};
// taito.cpp's D1GP, whose wheel is a DirectInput one: its link, its effects played by the player's wheel
static const WlGameOption g_d1gpOptions[] = {
    LINK_OPTION(2),
    {"FFB_DIRECT", WL_N("Effets joués par le volant"),
     WL_N("Coché : les effets du jeu (chocs, vibrations, ressort, amortisseur) sont envoyés tels quels au volant, qui les joue lui-même, comme "
          "sur la borne ; pour un volant DirectInput qui gère les effets. Décoché : windowsloader calcule leur somme et envoie une seule force, "
          "pour tous les volants. Un volant qui refuse un effet revient à la force calculée."),
     WL_OPTION_BOOL, NULL, 0, 0, "false", 0, NULL, NULL},
};
// taito.cpp's: Chase H.Q. 2, its link and its motor's force
static const WlGameOption g_chasehq2Options[] = {
    LINK_OPTION(2),
    {"FFB_STRENGTH", WL_N("Force du jeu (%)"), WL_N("La force que le jeu envoie au moteur du volant, réduite ou renforcée."),
     WL_OPTION_INT, NULL, 0, 200, "50", 0, NULL},
    {"FFB_AVERAGE", WL_N("Moyenne de la force (ms)"),
     WL_N("La force du jeu moyennée sur cette durée : ses coups à pleine force une image sur deux deviennent leur force moyenne. 0 : "
          "telle quelle."),
     WL_OPTION_INT, NULL, 0, 200, "0", 0, NULL},
    {"FFB_DAMPER", WL_N("Amortisseur du volant (%)"),
     WL_N("Un amortisseur joué par le volant lui-même, contre sa vitesse : un volant plus lourd à tourner. 0 : aucun."), WL_OPTION_INT,
     NULL, 0, 100, "100", 0, NULL},
    {"SOUND_VOLUME", WL_N("Volume du jeu (%)"),
     WL_N("Le volume du jeu dans le mélangeur de Windows ; le jeu y met lui-même celui de son menu de test, très bas sur une borne. 0 : "
          "celui du jeu."),
     WL_OPTION_INT, NULL, 0, 100, "100", 0, NULL},
    {"SOUND_GAIN", WL_N("Gain du son (dB)"),
     WL_N("Les sons du jeu plus forts d'autant (jusqu'au plein volume de DirectSound). Monter d'abord BGM et SE VOLUME dans le menu "
          "de test du jeu (plein volume à 18 ; 8 en usine, 17 dB en dessous). 0 : tels quels."),
     WL_OPTION_INT, NULL, 0, 20, "0", 0, NULL},
};
static const WlGameOption g_link8Options[] = {LINK_OPTION(8)};

// rawthrills.cpp's Batman: its players' profiles opened by an Aime card (its PIN typed for the
// player), kept on ArcServer. It draws at 1360x768 whatever its buffers: in a window, its full
// screen refused, it sizes them at the screen's (640x480 on a 31 kHz screen), which show only the
// picture's top left corner. Told a 1360x768 screen by default; any other value is safe too
// (wl_vscreen_picture)
static const WlGameOption g_batmanOptions[] = {
    {"VIRTUAL_DISPLAY", g_vscreenLabel, g_vscreenHelp, WL_OPTION_TEXT, NULL, 0, 0, "1360x768", 1, NULL},
    LINK_OPTION(8),
    {"AIME_ACCESS_CODE", WL_N("Numéro de carte Aime"), g_aimeCodeHelp, WL_OPTION_TEXT, NULL, 0, 0, "", 0, NULL},
    KEYCHIP_OPTION,
    WL_CARD_READER_OPTIONS,
    {"ARCSERVER", WL_N("Serveur des profils (ArcServer)"), g_arcserverHelp, WL_OPTION_TEXT, NULL, 0, 0, "", 1, NULL},
};

// rawthrills.cpp's The Fast and the Furious, Drift, SuperCars: the link, the Aime card, the lever's
// 1st at a race's start (FIRST_GEAR, shown on the controls page: g_controlsOptions)
static const char g_firstGearHelp[] =
    WL_N("Décoché, le levier est au point mort au départ, comme sur la borne : la 1re se passe avec GearUp ou Gear1. "
         "Coché, il est en 1re au lancement du jeu et au départ de chaque course (GearUp et GearDown seulement).");
static const WlGameOption g_rtcardOptions[] = {
    LINK_OPTION(8),
    // rawthrills_ffb.cpp's physics force feedback, as linuxloader's Cruis'n Blast's FFB_PHYSICS
    {"FFB_PHYSICS", WL_N("Retour de force physique"),
     WL_N("Ajoute à la force du jeu des effets lus sur la voiture en course : le poids du volant, le contre-braquage en glisse, "
          "le sol sous les roues, les bordures, le moteur, les passages de vitesse, les boosts et le nitro, les chocs et les "
          "atterrissages."),
     WL_OPTION_BOOL, NULL, 0, 0, "false", 0, NULL},
    {"FFB_PHYSICS_STEERING", WL_N("Poids du volant (%)"),
     WL_N("Le ressort et l'amortisseur du volant, plus durs avec la vitesse et en virage, plus légers sur la terre."), WL_OPTION_INT,
     NULL, 0, 200, "100", 0, NULL},
    {"FFB_PHYSICS_DRIFT", WL_N("Glisse (%)"), WL_N("Le volant tiré vers le contre-braquage quand la voiture glisse."), WL_OPTION_INT,
     NULL, 0, 200, "100", 0, NULL},
    {"FFB_PHYSICS_ROAD", WL_N("Route (%)"), WL_N("Le grain de l'asphalte, l'herbe et la terre sous les roues."), WL_OPTION_INT, NULL,
     0, 200, "100", 0, NULL},
    {"FFB_PHYSICS_ENGINE", WL_N("Moteur (%)"), WL_N("Les vibrations du moteur (plus fortes à l'arrêt au départ), le rupteur, les passages de vitesse, les boosts (double gaz, départ) et le nitro."), WL_OPTION_INT,
     NULL, 0, 200, "100", 0, NULL},
    {"FFB_PHYSICS_KERBS", WL_N("Bordures et bosses (%)"), WL_N("Les coups de chaque roue, les atterrissages."), WL_OPTION_INT, NULL, 0,
     200, "100", 0, NULL},
    {"FFB_PHYSICS_IMPACTS", WL_N("Chocs (%)"), WL_N("Les murs et les voitures touchés, de leur côté ; les bornes, lampadaires et barrières renversés ; une voiture qui pousse sur le côté ; le frottement le long d'un mur."),
     WL_OPTION_INT, NULL, 0, 200, "100", 0, NULL},
    {"FFB_PHYSICS_GAME", WL_N("Force du jeu (%)"), WL_N("La force que le jeu envoie lui-même au volant, gardée avec ces effets."),
     WL_OPTION_INT, NULL, 0, 200, "100", 0, NULL},
    {"AIME_ACCESS_CODE", WL_N("Numéro de carte Aime"), g_aimeCodeHelp, WL_OPTION_TEXT, NULL, 0, 0, "", 0, NULL},
    KEYCHIP_OPTION,
    WL_CARD_READER_OPTIONS,
    {"ARCSERVER", WL_N("Serveur des profils (ArcServer)"), g_arcserverHelp, WL_OPTION_TEXT, NULL, 0, 0, "", 1, NULL},
    {"FIRST_GEAR", WL_N("Démarrer la course en 1re"), g_firstGearHelp, WL_OPTION_BOOL, NULL, 0, 0, "false", 0, NULL},
};

// The options drawn on the controls page instead of the game's options page (a game's own,
// gameoptions.h)
static const char *const g_controlsOptions[] = {"FIRST_GEAR", NULL};

int wl_controls_option(const char *key)
{
    for (int i = 0; g_controlsOptions[i]; i++)
        if (!_stricmp(g_controlsOptions[i], key))
            return 1;
    return 0;
}

int wl_network_option(const char *key)
{
    return !_stricmp(key, "KEYCHIP");
}

// taito.cpp's Wacky Races: the link of 4, its password kept by an Aime card on ArcServer
static const WlGameOption g_wackyOptions[] = {
    LINK_OPTION(4),
    {"AIME_ACCESS_CODE", WL_N("Numéro de carte Aime"), g_aimeCodeHelp, WL_OPTION_TEXT, NULL, 0, 0, "", 0, NULL},
    KEYCHIP_OPTION,
    WL_CARD_READER_OPTIONS,
    {"ARCSERVER", WL_N("Serveur des profils (ArcServer)"), g_arcserverHelp, WL_OPTION_TEXT, NULL, 0, 0, "", 1, NULL},
};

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
    TABLE(id67),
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
    TABLE(crazyspeed),
    TABLE(dirtydrivin),
    TABLE(rf3d),
    TABLE(nascar),
    TABLE(stormrider),
    TABLE(bg4),
    TABLE(link4),
    TABLE(chasehq2),
    TABLE(d1gp),
    TABLE(link8),
    TABLE(batman),
    TABLE(rtcard),
    TABLE(wacky),
};

int wl_game_options_wide(const WlGameOption *table)
{
    return table && (table == g_rtcardOptions || table == g_id8Options);
}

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
        // ringedge.cpp: Initial D 6 and 7 the same (their server, their card), 8 with its physics force feedback
        {"initiald6", NULL, "id67"},
        {"initiald7", NULL, "id67"},
        {"initiald8", NULL, "id8"},
        {"daytona3", NULL, "daytona"},
        {"daytona3nse", NULL, "daytona"},
        {"wmmt5", NULL, "wmmt5"},
        {"wmmt5dxp", NULL, "wmmt5"},
        {"wmmt6", NULL, "wmmt6"},
        // taito.cpp: the links of 2 and 4 cabinets
        {"chasehq2", NULL, "chasehq2"},
        {"d1gp", NULL, "d1gp"},
        {"wacky", NULL, "wacky"}, // the link of 4, the Aime card
        {"vlimitr", NULL, "link4"},
        // rawthrills.cpp: the links of 8 cabinets (Dirty Drivin' has its own table), the Aime card of
        // the games with a PIN
        {"fnf", NULL, "rtcard"},
        {"fnfdrift", NULL, "rtcard"},
        {"fnfsb", NULL, "link8"},
        {"fnfsb2", NULL, "link8"},
        {"fnfsc", NULL, "rtcard"},
        {"nicktoons", NULL, "link8"}, // no PIN (its keypad's text never shown)
        {"h2overdrive", NULL, "link8"},
        {"cars", NULL, "link8"},
        {"snocross", NULL, "link8"},
    };
    if (!name)
        return NULL;
    for (int i = 0; i < (int)(sizeof alike / sizeof alike[0]); i++)
        if (!strcmp(alike[i].name, name) && (!alike[i].version || (version && !strcmp(alike[i].version, version))))
            return alike[i].id;
    int count;
    return wl_game_options_table(name, &count) ? name : NULL;
}

int wl_parse_bool(const char *v, int def)
{
    if (!_stricmp(v, "true") || !_stricmp(v, "yes") || !_stricmp(v, "on"))
        return 1;
    if (!_stricmp(v, "false") || !_stricmp(v, "no") || !_stricmp(v, "off"))
        return 0;
    char *end;
    long n = strtol(v, &end, 10);
    return end == v ? def : n != 0;
}

void wl_game_option_normalize(const WlGameOption *o, const char *read, char *out, int size)
{
    const char *v = read && read[0] ? read : o->def ? o->def : "";
    if (o->type != WL_OPTION_BOOL)
    {
        snprintf(out, size, "%s", v);
        return;
    }
    int on = wl_parse_bool(v, o->def && !_stricmp(o->def, "true"));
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
        const char *shown = "%d"; // a value with a name of its own (no % in it): the name
        for (const WlOptionChoice *c = o->choices; c && c->value; c++)
            if (atoi(c->value) == n)
                shown = wl_tr(c->label);
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.45f);
        if (ImGui::SliderInt(wl_tr(o->label), &n, o->min, o->max, shown))
        {
            snprintf(value, WL_OPTION_VALUE_SIZE, "%d", n);
            changed = 1;
        }
    }
    return changed;
}
