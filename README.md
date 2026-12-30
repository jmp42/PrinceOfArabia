# Prince of Arabia — portage Gamebuino META

Portage du jeu **Prince of Arabia** (Press Play On Tape, Arduboy FX, 2023, version 1.4) vers la Gamebuino META.
Dépôt d'origine : https://github.com/Press-Play-On-Tape/PrinceOfArabia

Crédits du jeu original : concept Jordan Mechner (Prince of Persia, 1989) ; code filmote, Mr.Blinky, acedent ;
graphismes clintonium-119, vampirics ; musique raspberrybrain. Le jeu affiche ces crédits au démarrage.

## Installation sur la console

Le jeu vit dans le dossier `prince_of_arabia` de la carte SD, celui que la bibliothèque META crée et
utilise pour ce croquis (`SD.chdir` au démarrage). Le dossier `sdcard/prince_of_arabia` du projet est
prêt à copier à la racine de la carte :

| Fichier | Rôle |
|---|---|
| `prince_of_arabia.bin` | binaire compilé, lancé par le loader de la META (n'importe quel nom en `.bin` convient au loader) |
| `FXDATA.BIN` | les 671 Ko de données du jeu : sprites, niveaux, musiques, cinématiques |
| `ICON.BMP`, `TITLESCREEN.BMP` | icône 32 x 32 et écran 80 x 64 affichés par le loader |
| `SAVE.BIN` | créé par le jeu à la première sauvegarde |

Autre possibilité : téléverser le croquis `prince_of_arabia.ino` depuis l'IDE Arduino, carte *Gamebuino META*
(bibliothèque Gamebuino META 1.2.x ou 1.3.x). Il faut quand même `FXDATA.BIN` dans le dossier sur la carte.

Si `FXDATA.BIN` est absent, la console affiche un diagnostic (carte initialisée, dossier, fichier) et s'arrête.
Au premier lancement, la page de crédits s'affiche (A pour continuer), puis l'écran de démarrage du jeu.

## Commandes

Croix directionnelle, A pour sauter (course + A pour le saut long), ramasser en position accroupie et
rengainer ; B pour dégainer face à un ennemi. Le pas prudent de l'original (touche Shift sur PC) est
**B maintenu + direction** ; accroupi (Bas), Bas + direction fait avancer à petits pas.

Différence avec l'Arduboy : le menu en jeu (reprendre, son, sauvegarder, charger) s'ouvre avec le bouton
**MENU** de la META, et non plus avec B. Sur l'Arduboy, B maintenu plus d'un dixième de seconde sans
direction ouvrait le menu, ce qui rendait le pas prudent difficile à déclencher. HOME : menu système.

## Performances mesurées sur la console

Mesure du 17/10/2026, niveau 1, bibliothèque META 1.2.0, affichage de debug réduit :

| Poste | Par image |
|---|---|
| images par seconde | 35 à 38 |
| envoi de l'écran (cases modifiées seulement) | 7 à 9 ms |
| dessin des sprites | 10 à 12 ms |
| lectures SD (sprite du prince) | 2 ms |
| logique du jeu | 3 à 4 ms |

La logique du jeu tourne à 45 pas par seconde quel que soit le débit d'affichage : si une image prend
plus de 22 ms, les pas manquants sont exécutés sans dessiner (au plus 3 par image). Le son coûte
environ 2 images par seconde (mixage logiciel de la bibliothèque).

## Mise au point

- **Traces série** : console branchée en USB, moniteur série à 115200 bauds. À l'ouverture des données :
  état de la carte SD, du dossier et du fichier. Toutes les 5 secondes : cadence et répartition du temps
  par image (envoi écran, dessin, SD, logique, pas de logique par image, compteurs de dessin).
- **Compteur à l'écran** : images par seconde en bas à gauche (`F` pour le couper).
- **Pilotage à distance** (`tools/console.py`) : un caractère par commande sur le port série.
  `A B U D L R` appui de 6 images, `a b u d l r` maintien d'une seconde, `P` capture d'écran (le tampon
  d'image est renvoyé sur le port et converti en PNG), `F` compteur à l'écran.
  Exemple : `python tools/console.py COM13 "w3 A w1.5 A w6 A w2 A w2 A w3 P r w2 P" captures`
- Tout cela disparaît en commentant `POA_SERIAL_DEBUG` en tête de `Arduboy2.h`.

## Architecture du portage

| Fichier | Rôle |
|---|---|
| `PrinceOfArabia_*.ino`, `PrinceOfArabia_CutScene.h`, `src/entities`, `src/utils`, `src/fonts`, `fxdata/fxdata.h` | Code du jeu d'origine. Modifications marquées `META port` : chemins des `#include`, fenêtre élargie et HUD déplacé dans `PrinceOfArabia_Render.ino`, clé de scène et indications de couche pour le rendu, une taille de table dans `PrinceOfArabia_Title.ino` (`uint24_t` fait 32 bits sur ARM). |
| `Arduboy2.h`, `PoaCompat_Arduboy2.cpp` | Sous-ensemble de l'API Arduboy2 / Arduboy2Ext : boutons, cadence, LED (NeoPixels), affichage. Rendu retenu par cases de 8 x 8 et envoi partiel vers le TFT (voir ci-dessous). |
| `ArduboyFX.h`, `PoaCompat_FX.cpp` | API ArduboyFX : lectures séquentielles, `drawBitmap`, scripts d'images (`drawFrame`), sauvegarde. Les données viennent de la carte SD, sauf les tranches conservées en flash. Table des couleurs par feuille de sprites. |
| `fx_flash_blob.cpp/.h` | Tranches de `FXDATA.BIN` embarquées en flash programme : tuiles, objets, HUD, table des sons (octets 34008 à 91646), tables de postures et de déplacements (515583 à 519620), tables de sauts (670091 à 670939). Généré par `tools/make_fxflash.py`. |
| `src/ArduboyTonesFX.h`, `PoaCompat_Tones.cpp` | Séquenceur de notes au format ArduboyTones, joué avec `gb.sound.tone()`. |
| `src/utils/FadeEffects.h`, `src/utils/Arduboy2Ext.h`, `Sprites.h` | Remplacements des fichiers d'origine qui touchaient directement au tampon écran AVR. |
| `config-gamebuino.h` | Mode d'affichage 160 x 128 en 16 couleurs. |

### Affichage

Le jeu garde son système de coordonnées 128 x 64 ; la META en montre une fenêtre de 160 x 128
(16 px de chaque côté, 32 px en haut et en bas), soit 13 colonnes de tuiles sur 4 rangées, la pièce
entière de l'original. Le HUD est sur le bord droit. Chaque image est colorée selon la feuille de sprites
dont elle provient : décor de fond gris sombre, sols et piliers gris clair (le gris de la palette META est
chaud, d'où l'aspect sable), prince blanc, gardes jaunes, squelettes beiges, ombre du miroir violette,
potions rouges ou vertes, torches orange, portes marron. Les éclairs des combats passent par un échange
de palette.

**Rendu retenu.** L'écran est découpé en 20 x 16 cases de 8 x 8 pixels. Les tuiles du décor ne sont
redessinées que dans les cases touchées par un sprite à l'image précédente (effacées en début d'image)
ou à l'image courante (tuiles de premier plan et HUD, dessinés après les sprites). Tout est redessiné
quand la clé de scène change (niveau, position, décalage vertical, contenu de la carte), pendant le fondu,
et hors du rendu de niveau (titre, cinématiques).

**Envoi partiel.** La bibliothèque META renvoie tout l'écran à chaque image (17 ms). Pendant `gb.update()`,
le TFT reçoit une taille nulle, ce qui court-circuite cet envoi ; les cases modifiées sont ensuite converties
par table de 256 entrées et envoyées par bandes de 8 lignes avec `tft.drawBuffer()`. L'écran complet est
envoyé lors d'un redessin complet, d'un changement de palette ou après le menu HOME.

## Outils

- `tools/make_fxflash.py` : génère `fx_flash_blob.cpp/.h`.
  `python tools/make_fxflash.py sdcard/prince_of_arabia/FXDATA.BIN . 34008:91646 515583:519620 670091:670939`
- `tools/console.py` : pilotage et captures sur la vraie console (voir Mise au point).
- `tools/emulator/` : émulateur META de Aoneill (copie de `D:\TT\Gamebuino\emulatoor`, flash portée à 1 Mo)
  piloté par une page HTML en mode synchrone. `build_emulator.sh` fabrique la variante émulateur (tout
  `FXDATA.BIN` en flash, `POA_EMULATOR_BUILD`, script d'édition de liens élargi) et `harness.html` ;
  `seq.js` décrit la séquence (attentes, boutons, captures, `profile()` pour échantillonner le compteur
  programme et attribuer le temps aux fonctions) ; capture avec Chrome :
  `chrome --headless=new --disable-gpu --hide-scrollbars --user-data-dir=<dossier> --window-size=660,1400 --screenshot=run.png file:///.../harness.html`

## Pistes

Peindre les tuiles en 16 couleurs ; affiner le timing de la musique (le séquenceur avance une fois
par image) ; réduire le coût du son.
