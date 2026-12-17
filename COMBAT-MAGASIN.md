# Combat en magasin des Initial D (plusieurs bornes en réseau local)

*[English](IN-STORE-BATTLE.md)*

Chaque borne a son PC, avec windowsloader et le jeu. Les bornes se trouvent par le réseau local du
magasin. Les PC sont sur le même réseau, par exemple 192.168.1.21 pour la borne 1 et 192.168.1.22 pour
la borne 2. Leurs adresses ne doivent pas changer : réservation DHCP ou adresse fixe.

Ça vaut pour Initial D Arcade Stage 6 AA, 7 AAX, 8 Infinity, Zero et THE ARCADE. Initial D 4 et 5 sont
des jeux Lindbergh, lancés par linuxloader, pas par windowsloader : voir son option `[Network] ID_SEAT`.

## Le réglage

Deux options dans la section du jeu de `windowsloader.ini` (ou le menu Tab → Options du jeu) :

- `LINK` : les adresses réelles des PC des bornes, la borne 1 d'abord. **La même ligne sur chaque PC.**
  Vide ou `OFF` : la borne joue seule, coupée du réseau local, comme avant.
- `CABINET` : le numéro de cette borne dans `LINK` (1, 2...). `0` : windowsloader le trouve tout seul
  d'après l'adresse du PC.

Le numéro de la borne est son siège. Il doit être le même que le siège réglé dans le jeu :

| Jeu | Section | Siège dans le jeu |
|:--|:--|:--|
| Initial D 6 AA | `[Game.initiald6]` | réglé par windowsloader : paire A, siège `CABINET` (bornes 1 et 2) |
| Initial D 7 AAX | `[Game.initiald7]` | réglé par windowsloader : paire A, siège `CABINET` (bornes 1 et 2) |
| Initial D 8 Infinity | `[Game.initiald8]` | réglé par windowsloader : `A1 (LEFT)` pour la borne 1, `A2 (RIGHT)` pour la borne 2 |
| Initial D Zero | `[Game.idz]` | menu de test du jeu, SEAT NUMBER |
| Initial D THE ARCADE | `[Game.idac]` | option `SEAT` (laissée sur `S`, le siège est pris dans `CABINET`) |

Le siège des menus de test est gardé dans la sauvegarde du jeu (`wl_sram.bin`, `wl_eeprom.bin`) ;
IDSeatLauncher garde une sauvegarde par siège. La lettre est la paire : deux bornes d'une même paire ont
la même (`A1` et `A2`) ; `Z` joue seule, sans chercher de jumelle. Sur Initial D 6, 7 et 8, windowsloader
écrit la paire A et le siège `CABINET` dans les réglages du jeu (`wl_eeprom.bin`, à 0x1000) une fois que
le jeu les a écrits lui-même : au premier lancement d'une sauvegarde neuve, la paire n'est prise qu'au
lancement suivant. Sans `LINK`, une paire A aux sièges 1 ou 2 redevient `Z` (seule), même réglée à la main. Une troisième
borne garde ses réglages (un siège 3 ou 4 est une autre paire, à régler à la main). Sur Initial D 8, le
`SEAT_NUMBER` de `initialD.ini` est sans effet.

Le menu de test (touche Test) relance le jeu : windowsloader le relance lui-même, avec les mêmes options
(`LINK`, `CABINET`, `--write-dir`, `--set`).

## Exemple : deux bornes

PC de la borne 1 (192.168.1.21), `windowsloader.ini` :

```ini
[Game.initiald8]
TITLE_SERVER = ARTEMIS
TITLE_HOST = 192.168.1.5
LINK = 192.168.1.21,192.168.1.22
CABINET = 1

[Game.idz]
TITLE_SERVER = ARTEMIS
TITLE_HOST = 192.168.1.5
LINK = 192.168.1.21,192.168.1.22
CABINET = 1

[Game.idac]
LINK = 192.168.1.21,192.168.1.22
CABINET = 1
```

PC de la borne 2 (192.168.1.22) : les mêmes lignes, sauf `CABINET = 2`.

Le serveur (ArcServer) tourne sur un autre PC que ceux des bornes. Sur le PC d'une borne, il n'est pas
pris en charge pour l'instant : son server box et le jeu d'Initial D 6, 7 et 8 de cette borne attendent
tous deux sur le port UDP 51457, et les paquets du jeu partis de ce port seraient pris pour ceux du
serveur par l'autre borne.

En ligne de commande, la même chose :
`windowsloader.exe --set Game.LINK=192.168.1.21,192.168.1.22 --set Game.CABINET=2 <jeu>`.

`LINK = AUTO` : les bornes se trouvent seules sur le réseau (UDP 50765) et prennent les numéros libres
dans l'ordre où elles démarrent. Le siège du jeu doit quand même correspondre : mieux vaut écrire les
adresses. Initial D Zero refuse `AUTO` (son server box doit tourner sur la borne 1).

## Ce que fait windowsloader

### Initial D 6, 7 et 8

- Chaque borne a sa propre carte réseau, vue par le jeu : 192.168.1.(10 + n), MAC 00:D0:F1:01:02:(08 + n − 1).
  La borne 1 garde celle d'une borne seule (192.168.1.11, MAC …:08).
- Le jeu peut parler aux PC de `LINK`, et à eux seuls sur le réseau local. Une adresse 192.168.1.(10 + n)
  est envoyée au PC de la borne n ; ce qui vient du PC n arrive au jeu avec cette adresse.
- Ses diffusions (la recherche du server box et du siège jumeau, sur 192.168.37.255, port
  STORE_SERVER_PORT + 10 : 51457 pour Initial D 8) vont au serveur (`TITLE_HOST`, comme avant) **et**
  aux autres PC de `LINK`, sur le même port.
- Les paquets de la paire envoyés au server box (lien de paire, commande 4 et ses réponses) vont aussi
  aux autres bornes de `LINK`, avec l'adresse de la borne qui les envoie (à +0x24), comme les ferait
  passer un vrai server box ; celui d'ArcServer ne les fait pas passer. Sans cela : « timeout(pair) »
  et STORE_NETWORK_NG. La recherche du server box (0x0E) et le signe de vie (0x10) restent à lui.
- Chaque borne a son propre numéro de carte mère (`AAMN-01A0000000n`), écrit dans l'eeprom.
- Le jeu prend sa propre adresse, celle qu'il met dans ses paquets de paire et où son siège jumeau lui
  écrit directement, sur sa carte du réseau du magasin (192.168.37.0) : il la cherche dans 192.168.1.0,
  le réseau de `LINK` (correctif trouvé par motif dans Initial D 6, 7 et 8). Sans cela, son adresse
  est 0.0.0.0 et la paire n'est pas reconnue (« Connect to the pair cabinet to play! »).
- La paire et le siège dans les réglages du jeu (voir plus haut).
- Ses connexions aux serveurs (ports d'Initial D 7 et 6 renvoyés vers ceux d'Initial D 8) ne changent pas.

### Initial D Zero

- Comme SWDC : borne n = 192.168.172.(10 + n), MAC …:(04 + n − 1), traduite vers le PC n dans les deux sens.
- Ses diffusions vont à chaque PC de `LINK` (le sien compris) au lieu de rester sur le PC.
- Le server box du magasin (`ServerBoxD8_Nu_x64.exe`, lancé avec le jeu) ne reste que sur la borne 1 :
  sur les autres, il s'arrête aussitôt (journal : « the shop's server box is cabinet 1's »).
- Chaque borne a son numéro de série de carte (`AAVE-01A9999999n` à partir de la borne 2) : avec le
  même, le server box ne répond qu'à la première borne (« Connection cannot confirm »).
- amdaemon de la borne n voit la même carte réseau que le jeu (192.168.172.(10 + n)), et non celle de
  la borne 1.
- Le jeu prend sa propre adresse sur sa carte du réseau du magasin (192.168.158.0) : il la cherche dans
  192.168.172.0, le réseau de `LINK` (correctif de la version 2.30). Sans cela, son adresse est 0.0.0.0,
  le siège jumeau ne lui écrit pas directement et le contrôle du réseau du magasin échoue (ERROR 8402).

### Initial D THE ARCADE

- Comme SWDC : borne n = 192.168.172.(10 + n), MAC …:(05 + n − 1), diffusions vers chaque PC de `LINK`.
- `SEAT` laissé sur `S` (seul) : le siège écrit dans les DIP switches est `CABINET` (1 à 4, écrit dans
  le fichier ; avec `LINK = AUTO` ou `CABINET = 0`, régler `SEAT` à la main). Le siège 1 sert aussi de
  serveur de livraison. Comme toujours pour `SEAT`, amdaemon le prend au lancement suivant celui qui a
  créé `sysfile.dat`.

## Le journal

Au lancement, avec `LINK` :

```
link: cabinet 2 of 2, its PC 192.168.1.22
link: LINK's PCs are the game's peers, its other sockets as they were (...)
initiald8: shop battle, cabinet 2 of 2 (1=192.168.1.21, 2=192.168.1.22): its card 192.168.1.12, ...
```

Puis les premiers paquets échangés avec chaque borne (« link: sent to cabinet 1 ... », « received from »)
et leur compte toutes les 10 s. Sans `LINK` : « no LINK: the cabinet plays alone ».

## À savoir

- Le pare-feu de Windows doit laisser passer windowsloader et le jeu sur le réseau privé (UDP et TCP).
- Initial D 6, 7 et 8 : la server box du magasin est celle d'ArcServer (`TITLE_HOST`). Elle répond à
  l'authentification et au signe de vie des bornes, pas encore au reste : le combat
  entre les deux sièges d'une même paire passe par leur lien direct ; celui entre paires et le combat en
  tag ont besoin d'une server box plus complète. La borne compte la server box perdue, et la paire avec
  elle, quand elle n'en reçoit rien pendant 20 s : la server box doit répondre à chaque signe de vie
  (0x10), sinon la paire se défait toutes les 22 s et le combat en magasin reste fermé.
- Essayé avec deux Initial D 8 sur un PC (voir plus bas) : paire A reconnue des deux côtés, ALL.Net et
  écran de démo.
- Essayé sur deux bornes réelles (deux PC, ArcServer sur un troisième) : Initial D Zero, combat en
  magasin joué ; Initial D 8, paire gardée, mode coopératif à deux ouvert et combat en magasin
  ouvert ; Initial D 6, combat en magasin trouvé des deux côtés jusqu'à l'écran avant la course ;
  Initial D 7, paire reconnue et gardée. Pas encore de course jusqu'au bout sur Initial D 6, 7 et 8.

## Essayer sur un seul PC

Quand toutes les adresses de `LINK` sont en 127.x, les bornes sont sur le même PC : chacune prend la
sienne (127.0.0.1, 127.0.0.2…) pour ses serveurs et ses sockets, et un relais garde l'accès des sockets
du jeu aux serveurs (ArcServer). Chaque borne a son dossier d'écriture, donc sa sauvegarde et son siège.
Depuis le dossier de windowsloader, une fois avec K = 1, une fois avec K = 2 :

```
windowsloader.exe -c windowsloader.ini --write-dir essai\bK --log essai\bK.log --set Display.DISPLAY_MODE=WINDOW --set Game.LINK=127.0.0.1,127.0.0.2 --set Game.CABINET=K "<exe d'Initial D 8>"
```

La paire et le siège de chacune sont pris au deuxième lancement (voir plus haut). Les touches ne vont
qu'à la fenêtre qui a le focus.
