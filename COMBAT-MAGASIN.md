# Combat en magasin des Initial D (plusieurs bornes en réseau local)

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
| Initial D 6 AA | `[Game.initiald6]` | menu de test du jeu, SEAT NUMBER |
| Initial D 7 AAX | `[Game.initiald7]` | menu de test du jeu, SEAT NUMBER |
| Initial D 8 Infinity | `[Game.initiald8]` | menu de test du jeu, GAME ASSIGNMENTS → SEAT : `A1 (LEFT)` pour la borne 1, `A2 (RIGHT)` pour la borne 2 |
| Initial D Zero | `[Game.idz]` | menu de test du jeu, SEAT NUMBER |
| Initial D THE ARCADE | `[Game.idac]` | option `SEAT` (laissée sur `S`, le siège est pris dans `CABINET`) |

Le siège des menus de test est gardé dans la sauvegarde du jeu (`wl_sram.bin`, `wl_eeprom.bin`). Il se
règle une fois par PC ; IDSeatLauncher garde une sauvegarde par siège. Sur Initial D 8, le `SEAT_NUMBER`
de `initialD.ini` est sans effet. La lettre est la paire : deux bornes d'une même paire ont la même
(`A1` et `A2`) ; `Z` joue seule, sans chercher de jumelle.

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

Le serveur (ArcServer) peut aussi tourner sur le PC d'une borne : `TITLE_HOST = 192.168.1.21`.
Ce que le jeu envoie à cette adresse va alors au serveur (ports d'Initial D 6 et 7 renvoyés, routage
d'ALL.Net), et ses réponses gardent l'adresse du serveur. La borne 1 reste jointe par son adresse du
réseau du jeu (192.168.1.11). Pas encore essayé sur deux PC.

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
- Ses connexions aux serveurs (ports d'Initial D 7 et 6 renvoyés vers ceux d'Initial D 8) ne changent pas.

### Initial D Zero

- Comme SWDC : borne n = 192.168.172.(10 + n), MAC …:(04 + n − 1), traduite vers le PC n dans les deux sens.
- Ses diffusions vont à chaque PC de `LINK` (le sien compris) au lieu de rester sur le PC.
- Le server box du magasin (`ServerBoxD8_Nu_x64.exe`, lancé avec le jeu) ne reste que sur la borne 1 :
  sur les autres, il s'arrête aussitôt (journal : « the shop's server box is cabinet 1's »).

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
  tag ont besoin d'une server box plus complète.
- Essayé avec deux Initial D 8 sur un PC (voir plus bas) : paire A reconnue des deux côtés, ALL.Net et
  écran de démo. Pas encore de course entre les deux, ni sur deux PC.

## Essayer sur un seul PC

Quand toutes les adresses de `LINK` sont en 127.x, les bornes sont sur le même PC : chacune prend la
sienne (127.0.0.1, 127.0.0.2…) pour ses serveurs et ses sockets, et un relais garde l'accès des sockets
du jeu aux serveurs (ArcServer). Chaque borne a son dossier d'écriture, donc sa sauvegarde et son siège.
Depuis le dossier de windowsloader, une fois avec K = 1, une fois avec K = 2 :

```
windowsloader.exe -c windowsloader.ini --write-dir essai\bK --log essai\bK.log --set Display.DISPLAY_MODE=WINDOW --set Game.LINK=127.0.0.1,127.0.0.2 --set Game.CABINET=K "<exe d'Initial D 8>"
```

Puis régler le siège de chacune dans son menu de test (`A1 (LEFT)`, `A2 (RIGHT)`). Les touches ne
vont qu'à la fenêtre qui a le focus.
