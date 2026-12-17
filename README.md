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
- **HAUT / BAS** pour tourner les pages, **FN** pour le menu de lecture : taille du texte (normale ou grande), revenir au début, bibliothèque, supprimer le livre.
- **Appui long sur FN** sur un livre de la liste : reprendre, reprendre depuis le début, marquer comme lu ou non lu, supprimer, ou sélectionner plusieurs livres pour les supprimer d'un coup.
- La **page où l'on s'est arrêté** est gardée en mémoire, même après un redémarrage.
- Pour ajouter des livres : Réglages → Activer l'OTG, la carte SD apparaît comme une clé USB sur l'ordinateur.
- Seuls les livres **sans DRM** peuvent être lus, par exemple ceux du Projet Gutenberg ou d'« Ebooks libres et gratuits ».

## Autres nouveautés

- **Sélection multiple** dans Notes (notes et idées) et Tâches : dans le menu d'un élément, « Sélectionner plusieurs », puis FN pour cocher et appui long sur FN pour marquer terminées, convertir en tâches ou supprimer (avec confirmation).
- **Menu Alimentation** : un appui long sur PWR propose de mettre en veille, redémarrer ou éteindre.
- **Écran de veille** : « Mettre en veille » affiche un écran noir avec « En veille », l'heure de mise en veille, la date et comment réveiller la carte.
- **Écran « Éteint »** : à l'arrêt depuis le menu Alimentation, l'écran affiche « Éteint », l'heure, la date et comment rallumer la carte ; l'e-paper le garde sans courant.
- **Délai de mise en veille réglable** dans Réglages : 1, 3, 5, 10 ou 30 minutes, ou jamais.
- **Réveil par mouvement** au choix dans Réglages (éteint par défaut : seuls les boutons réveillent la carte).
- **Barre de progression des tâches** plus grande sur l'accueil.

## Commandes de cette version

| Commande | Action |
| --- | --- |
| Bascule haut / bas | Déplacer la sélection ; tourner les pages dans un livre |
| Bascule bas, maintenue | Sortir d'une liste, d'une sélection ou d'un livre |
| Bascule centre (FN), appui court | Valider |
| FN, appui long | Menu d'un livre, ou actions sur la sélection |
| BOOT, appui court | **Retour** (ferme le menu, sort de la liste, sinon accueil) ; réveille la carte |
| BOOT, maintenu | Enregistrer : l'enregistrement s'arrête au relâchement |
| PWR, appui court | Verrouiller ou déverrouiller l'écran |
| PWR, maintenu ~1 s | Menu Alimentation : veille, redémarrer, éteindre |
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
