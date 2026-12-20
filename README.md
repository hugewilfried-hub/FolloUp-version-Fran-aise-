# FolloUp-version-Française-
Il s'agit tous simplement du projet original FolloUp crée par alxvtoronto que j'ai trouver sur MarkerWorld et que je vous tester mais la tuile je ne suis pas très bon en anglais j'ai donc demander a mon fidel Claude AI de me faire une version Française que je vous partage avec quelque modification. 

## Ce que contient cette version

Le projet d'origine est [FolloUp / folloup-sticky](https://github.com/alxv2016/folloup-sticky) d'Alex Vong, publié sous licence GPL v3 (voir `LICENSE`). Cette version reste sous la même licence.

Modifications par rapport à l'original :

- **Interface entièrement en français** (le script `scripts/translate_fr.py` applique la traduction).
- **Mémoire** : réglages ESP-IDF revus (`sdkconfig.defaults`) pour que la carte démarre sans manquer de mémoire interne, et tampons HTTPS placés en PSRAM.
- **Gemini** : passage au modèle `gemini-3.5-flash-lite`, l'ancien n'étant plus disponible pour les nouveaux comptes.
- **Wi-Fi** : jusqu'à 5 réseaux retenus. La carte bascule toute seule sur celui qui est disponible.
- **Réglages des sons** : couper le son des touches, couper les signaux sonores, couper la relecture de la note après l'enregistrement, et régler le volume (5 niveaux).
- Quelques corrections d'affichage (textes qui se chevauchaient).

## 📚 Liseuse de livres

L'écran e-paper s'y prête bien : il ne consomme rien quand il affiche une page et se lit comme du papier.

- Un bouton **« Livres »** sur l'accueil ouvre une bibliothèque : les fichiers **EPUB** et **TXT** du dossier `Livres` de la carte SD, avec le pourcentage lu de chaque livre (« Lu » quand il est terminé).
- **HAUT / BAS** pour tourner les pages, **FN** pour le menu « Lecture » (détails ci-dessous).
- **Appui long sur FN** sur un livre de la liste : reprendre, reprendre depuis le début, marquer comme lu ou non lu, supprimer, ou sélectionner plusieurs livres pour les supprimer d'un coup.
- La **page où l'on s'est arrêté** est gardée en mémoire, même après un redémarrage.
- Pour ajouter des livres : Réglages → Activer l'OTG, la carte SD apparaît comme une clé USB sur l'ordinateur.
- Seuls les livres **sans DRM** peuvent être lus, par exemple ceux du Projet Gutenberg ou d'« Ebooks libres et gratuits ».

### Le menu « Lecture » (FN pendant la lecture)

| Ligne | Ce qu'elle fait |
| --- | --- |
| **Chapitres** | Liste des chapitres, avec celui en cours de lecture déjà choisi : FN pour y aller. Pour un EPUB, c'est le sommaire du livre ; pour un TXT, les lignes qui commencent par « Chapitre », « Partie », « Prologue »… La ligne n'apparaît pas si le livre n'a pas de chapitres. |
| **Marquer cette page** | Pose un marque-page. En bas de l'écran, la page affiche alors « Marque-page · 12 / 300 ». Sur une page marquée, la ligne devient **Retirer le marque-page**. |
| **Marque-pages (n)** | Liste des marque-pages du livre (« p. 12 · début du texte… ») : FN pour y aller. La dernière ligne, **Supprimer un marque-page**, ouvre « Supprimer lequel ? » : choisissez-en un (la liste se rouvre pour en supprimer un autre, BOOT pour arrêter), ou **Tout supprimer**. Jusqu'à 20 marque-pages par livre, gardés après un redémarrage. |
| **Taille du texte** | Petit, Normal, Grand ou Très grand. La lecture reprend au même endroit et le choix est gardé. |
| **Revenir au début** | Retour à la première page. |
| **Bibliothèque** | Retour à la liste des livres. |
| **Supprimer ce livre** | Supprime le fichier de la carte SD (avec confirmation). |

Quand un menu a plus de lignes qu'il ne peut en afficher, un petit **ascenseur** apparaît à droite : la partie noire montre la portion de la liste visible.

## 🎧 Boîte à histoires

Une boîte à histoires interactive, dans l'esprit des conteuses pour enfants : l'enfant écoute une histoire, regarde son image à l'écran et choisit lui-même la suite avec les boutons.

### Ce qu'il faut savoir

- Un bouton **« Histoires »** sur l'accueil ouvre la liste des histoires.
- Les histoires sont des **packs au format STUdio**, le format ouvert de la communauté (créé par le logiciel libre [STUdio](https://github.com/marian-m12l/studio)). Un pack est un fichier `.zip` qui contient un fichier `story.json` (le déroulé de l'histoire et ses choix) et un dossier `assets` (les images et les sons).
- Le son sort par le **haut-parleur de la carte**. La carte n'a pas de prise casque, et sa puce ne gère pas les casques Bluetooth audio.
- Les images (prévues en couleur, 320 × 240) sont affichées en **noir et blanc tramé** sur l'écran e-paper.

### Ajouter une histoire

1. Créez le dossier **`Histoires`** à la racine de la carte SD, s'il n'existe pas encore. Il est aussi créé tout seul à la première ouverture de l'écran « Histoires ».
2. Copiez le pack **`.zip`** dans ce dossier, tel quel. C'est le plus rapide : un seul gros fichier se copie en quelques secondes.
3. Pour copier, au choix :
   - **lecteur de carte SD** (le plus rapide) : éteignez la carte (PWR maintenu, puis « Éteindre »), retirez la carte microSD, copiez, éjectez-la proprement, puis remettez-la ;
   - **OTG** : Réglages → Activer l'OTG. La carte SD apparaît comme une clé USB, mais la copie est lente (environ 1 Mo/s).
4. Ouvrez « Histoires » : un pack pas encore ouvert porte le badge **« Nouvelle »**.

**À la première ouverture**, la carte décompresse le `.zip` dans un dossier du même nom, une seule fois. Cela prend environ une minute pour 50 à 100 Mo, selon la carte SD, et un pourcentage s'affiche pendant ce temps. Le `.zip` est gardé. Si l'installation est coupée, elle reprend simplement du début à l'ouverture suivante.

Vous pouvez aussi décompresser le pack sur l'ordinateur et copier le **dossier** dans `Histoires`. Il faut que `story.json` soit directement dans ce dossier, à côté de `assets`. Attention : un dossier de centaines de petits fichiers se copie beaucoup plus lentement qu'un seul `.zip`.

### Commandes pendant une histoire

| Bouton | Action |
| --- | --- |
| Bascule haut / bas | Choisir parmi les propositions (quand l'histoire offre un choix), au relâchement du bouton |
| Bascule haut, maintenue | Volume suivant : 1 à 5, puis retour à 1 (« Volume n / 5 » s'affiche, le niveau est gardé) |
| FN, appui court | Valider le choix ou passer à la suite ; reprendre après une pause |
| FN, appui long | Mettre en pause ou reprendre |
| BOOT, appui court | Retour, comme le bouton « maison » d'une conteuse |
| Bascule bas, maintenue | Quitter l'histoire et revenir à la liste |

Le bas de l'écran rappelle les boutons utilisables à chaque étape. Beaucoup d'étapes s'enchaînent toutes seules à la fin du son.

**Volume** : pendant une histoire, le haut-parleur passe au maximum et l'histoire règle son propre volume. Le niveau 4 (par défaut) joue le son tel qu'il est enregistré ; le niveau 5 l'amplifie, avec un limiteur qui évite la saturation. En quittant l'histoire, le volume choisi dans Réglages revient.

### Limites

- Sons acceptés : **MP3** et **WAV**. Les sons **OGG** ne sont pas lus : convertissez-les en MP3 dans STUdio.
- Images acceptées : PNG, JPEG (sauf JPEG « progressif ») et BMP.
- Les packs **protégés** achetés sur une boutique officielle ne sont pas lisibles. Seuls les packs au format STUdio ouvert fonctionnent, par exemple ceux que vous créez vous-même avec STUdio.
- Pendant la lecture, la carte ne se met pas en veille. En pause, elle peut s'endormir selon le délai choisi dans Réglages.

## 🔒 Journal intime

Un journal secret, protégé par un code à 4 chiffres. Les notes s'enregistrent à la voix, comme les notes normales, mais restent cachées et chiffrées.

### Ce qu'il faut savoir

- Un bouton **« Journal intime »** sur l'accueil ouvre le journal.
- Les notes du journal n'apparaissent **jamais** dans Notes, Tâches ou Idées.
- Elles sont **chiffrées** (AES-256) dans le dossier `Journal` de la carte SD : sur un ordinateur, ces fichiers sont illisibles. Seule la FolloUp, avec le bon code, peut les lire.
- Comme les notes normales, chaque note est **transcrite par Gemini** : le son est envoyé à Google pour la transcription, puis le texte est chiffré sur la carte.
- Le journal se **verrouille tout seul** quand vous le quittez, quand l'écran se met en veille ou quand vous verrouillez la carte (PWR). Il faut alors retaper le code.

### Choisir le code (première fois)

1. Ouvrez « Journal intime ».
2. **Bascule haut / bas** : change le chiffre de la case encadrée.
3. **FN** : valide le chiffre et passe à la case suivante. **BOOT** efface le dernier chiffre.
4. Après les 4 chiffres, tapez le même code une deuxième fois pour le confirmer.

Ensuite, le même écran demande le code à chaque ouverture. Après **5 codes faux**, il faut attendre 1 minute.

### Utiliser le journal

| Commande | Action |
| --- | --- |
| BOOT, maintenu | Enregistrer une note. À la fin : « Garder dans le journal » ou « Jeter » |
| Bascule haut / bas | Choisir une note ; tourner les pages d'une note |
| FN, appui court | Lire la note choisie |
| FN, appui long | Menu de la note : Écouter, Supprimer, Fermer |
| Bascule bas, maintenue | Revenir de la note à la liste |

### Changer le code

Dans **Réglages**, bouton **« Code journal »** (à côté de « Guide ») : tapez le code actuel, puis le nouveau code deux fois. Les notes déjà écrites restent lisibles avec le nouveau code.

### Code oublié

Sur l'écran du code, **FN appui long** → « Tout effacer et choisir un code ». **Toutes les notes du journal sont supprimées** : sans le code, personne ne peut les relire, même pas vous. Ensuite, choisissez un nouveau code.

## Autres nouveautés

- **Sélection multiple** dans Notes (notes et idées) et Tâches : dans le menu d'un élément, « Sélectionner plusieurs », puis FN pour cocher et appui long sur FN pour marquer terminées, convertir en tâches ou supprimer (avec confirmation).
- **Menu Alimentation** : un appui long sur PWR propose de redémarrer ou d'éteindre la carte.
- **Écran « Éteint »** : à l'arrêt depuis le menu Alimentation, l'écran affiche « Éteint », l'heure, la date et comment rallumer la carte ; l'e-paper le garde sans courant.
- **Délai de mise en veille réglable** dans Réglages : 1, 3, 5, 10 ou 30 minutes, ou jamais.
- **Réveil par mouvement** au choix dans Réglages (éteint par défaut : seuls les boutons réveillent la carte).
- **Barre de progression des tâches** plus grande sur l'accueil.
- **Journal intime** : voir la section plus haut.
- **Ascenseur** dans les menus qui ont des lignes cachées.

## Commandes de cette version

| Commande | Action |
| --- | --- |
| Bascule haut / bas | Déplacer la sélection ; tourner les pages dans un livre ; choisir dans une histoire ; changer un chiffre du code du journal |
| Bascule haut, maintenue | Volume dans une histoire |
| Bascule bas, maintenue | Sortir d'une liste, d'une sélection, d'un livre ou d'une histoire |
| Bascule centre (FN), appui court | Valider |
| FN, appui long | Menu d'un livre, actions sur la sélection ; pause dans une histoire |
| BOOT, appui court | **Retour** (ferme le menu, sort de la liste, sinon accueil ; « maison » dans une histoire) ; réveille la carte |
| BOOT, maintenu | Enregistrer : l'enregistrement s'arrête au relâchement (dans le journal intime, la note reste secrète) |
| PWR, appui court | Verrouiller ou déverrouiller l'écran |
| PWR, maintenu ~1 s | Menu Alimentation : redémarrer, éteindre |
| PWR, maintenu 6 s | Coupure matérielle |

Matériel : [Waveshare ESP32-S3-ePaper-3.97](https://docs.waveshare.com/ESP32-S3-ePaper-3.97), avec une carte microSD (32 Go en FAT32 testée). Compilation avec ESP-IDF v5.5.

Une clé API Gemini personnelle est nécessaire. Elle se saisit sur l'appareil via le portail web (Réglages → Point d'accès) et n'est jamais incluse dans ce dépôt.

---

# Description d'origine (en anglais)

# Followup Product Introduction

Followup is a place to capture your thoughts — whether it's an idea, a to-do, or just a note. Record what's on your mind at that light-bulb moment, before it slips away, and Followup helps you organize it afterward. With Gemini, your recordings are transcribed and summarized automatically. Everything is stored on your SD card.

It runs on the [Waveshare ESP32-S3-ePaper-3.97](https://docs.waveshare.com/ESP32-S3-ePaper-3.97), so your thoughts live on a quiet, always-on screen you can place anywhere — a constant, low-interruption reminder instead of one more notification buried in your phone.

## One-Sentence Positioning

**Followup is a voice-first thought-capture companion on always-on ePaper: record ideas, to-dos, and notes in the moment, let Gemini transcribe and summarize them, and keep the ones that matter in front of you as stickies.**

## What It Is Suitable For

- Capturing a sudden idea by voice at the light-bulb moment, before it's forgotten
- Jotting quick to-dos and notes hands-free while you're in the middle of something else
- Keeping a small, always-visible set of follow-ups on a desk, fridge, or wall
- Revisiting past ideas later to decide what's still worth pursuing
- Anyone who wants their thoughts organized without living inside another app on their phone

## Key Features

### 1. Capture at the Light-Bulb Moment

Press record and speak. Every capture starts as a voice recording, tagged as an **Idea**, a **To-do**, or a **Note**, so you can get the thought down the instant it arrives without stopping to type.

### 2. Gemini Transcription and Summarization

Once a recording is saved, Gemini transcribes the audio and summarizes it — turning a rambling voice memo into readable text and a concise summary you can scan at a glance.

A Gemini API key from [Google AI Studio](https://aistudio.google.com/) is required. You can get started on the free tier, subject to Gemini's free-tier limits, or use a paid account to transcribe without those limits.

### 3. Everything Stored on Your SD Card

Recordings, transcripts, and summaries are stored locally on the device's SD card. Your thoughts stay with you, on your own storage.

### 4. Vibe-Check Your Ideas

Ideas don't all age well. Review each one and decide whether it's still a vibe worth keeping — or something to trash so you can move on with a clear head.

### 5. Follow Up on Tasks and Notes

Mark a task or note as a follow-up to keep it on your radar. Followup helps you stay on track and focused on what actually needs doing next.

### 6. Display Your Follow-Ups as Stickies

Pin your follow-ups to the ePaper display as sticky notes. Because the screen is always on and low-power, they stay in front of you as a constant, gentle reminder.

## Typical Applications

| Application | Description |
| --- | --- |
| Idea | Capture a spark by voice and revisit it later with a vibe check |
| To-do | Record a task hands-free and follow up until it's done |
| Note | Keep a quick thought or reminder, transcribed and summarized |
| Follow-up | Flag the items that matter so they stay top of mind |
| Stickies | Display your active follow-ups on the ePaper as always-on reminders |
| Summaries | Let Gemini condense long recordings into a glanceable summary |

## Brief Specifications

Followup runs on the [Waveshare ESP32-S3-ePaper-3.97](https://docs.waveshare.com/ESP32-S3-ePaper-3.97).

| Item | Information |
| --- | --- |
| Product Name | Followup (on ESP32-S3-ePaper-3.97) |
| Product Type | Voice-capture notes app on an ePaper terminal |
| MCU | ESP32-S3R8, dual-core Xtensa LX7 up to 240MHz |
| Memory | 8MB PSRAM, 16MB flash |
| Screen | 3.97-inch black-and-white ePaper, 800 x 480, SSD1677 controller |
| Interaction | Buttons only — this board has no touchscreen (see [Controls](#controls)) |
| Connectivity | 2.4GHz Wi-Fi (802.11 b/g/n), Bluetooth 5 (LE) |
| Audio | ES8311 codec, onboard microphone, NS4150B amplifier, speaker header |
| Sensors | QMI8658 6-axis IMU, PCF85063 real-time clock |
| Power | AXP2101 PMIC, 3.7V lithium battery (MX1.25 connector), USB-C charging |
| Storage | microSD card (recordings, transcripts, summaries) |
| AI | Gemini (cloud) transcription and summarization, over Wi-Fi |

The board also carries an SHTC3 temperature/humidity sensor on the shared I2C bus. Followup does not currently read it.

## Controls

Followup is driven entirely by the three physical controls: a rocker, the BOOT button, and the PWR button.

| Control | Action |
| --- | --- |
| Rocker up / down | Move the selection; hold to repeat |
| Rocker down, held | Back out of a list or card you have entered |
| Rocker middle | Select / confirm |
| BOOT, tap | Select / confirm |
| BOOT, press and hold | Record — recording starts on the hold and stops when you let go |
| PWR, tap | Lock the screen, or unlock it |
| PWR, hold ~1s | Open the shutdown confirmation |
| PWR, hold 6s | Hardware power-off, straight from the PMIC |

Recording is exclusive to BOOT, so no other control can start or stop a capture by accident. The 6-second PWR hold bypasses the firmware entirely and always cuts power.

## Product Value Summary

The value of Followup is a quiet, always-visible place to catch your thoughts and keep the important ones in front of you. Instead of losing an idea to a forgotten note app or burying a task in a notification stream, you speak it in the moment, let Gemini turn it into clean text and a summary, and keep everything private on your SD card.

Ideas get a vibe check so you only carry forward what still matters. Tasks and notes become follow-ups so you stay on track. And the ones you care about most sit on the ePaper as stickies — a steady, low-interruption reminder of what's next.
