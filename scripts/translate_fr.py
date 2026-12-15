#!/usr/bin/env python3
"""Traduit en français les textes affichés par FolloUp.

Chaque entrée remplace une chaîne C++ exacte (guillemets compris) dans un fichier
donné. Le script s'arrête sans rien écrire si une chaîne attendue est absente :
c'est le signe que le code d'origine a changé et que la table doit être revue.

Les textes sont écrits directement en UTF-8 : le firmware sait les afficher
(voir components/epaper_ui/bitmap_font.cpp).

Utilisation, depuis la racine du projet :
    python scripts/translate_fr.py           # applique la traduction
    python scripts/translate_fr.py --check   # vérifie seulement
"""

from __future__ import annotations

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

# (fichier, texte d'origine, traduction). Les guillemets font partie du texte.
TRANSLATIONS: dict[str, list[tuple[str, str]]] = {
    "main/app_shell.cpp": [
        ('"Audio only follow-up item."', '"Suivi audio uniquement."'),
        ('"Follow up on a thought to view"', '"Ajoutez une pensée au suivi pour la voir"'),
        ('"Save recording as"', '"Enregistrer comme"'),
        ('"Transcribing recording..."', '"Transcription en cours..."'),
        ('"Transcript saved to SD"', '"Transcription enregistrée"'),
        ('"Gemini quota exceeded"', '"Quota Gemini dépassé"'),
        ('"Transcription failed"', '"Échec de la transcription"'),
        ('"Recording saved to SD"', '"Enregistrement sauvegardé"'),
        ('"Recording failed"', '"Échec de l\'enregistrement"'),
        ('"Summary failed"', '"Échec du résumé"'),
    ],
    "main/dashboard_page_coordinator.cpp": [
        ('"Capture your first note with the mic"', '"Enregistrez votre première note avec le micro"'),
        ('"Task tracker"', '"Tâches"'),
        ('" completed"', '" terminées"'),
        ('"No tasks yet"', '"Aucune tâche"'),
    ],
    "main/dashboard_page_runtime.cpp": [
        ('"Coming soon"', '"Bientôt disponible"'),
    ],
    "main/details_page_coordinator.cpp": [
        ('"No transcript available."', '"Aucune transcription disponible."'),
        ('"Details"', '"Détails"'),
        ('"Task"', '"Tâche"'),
        ('"Idea"', '"Idée"'),
        ('"Back"', '"Retour"'),
        ('"Play"', '"Écouter"'),
        ('"Transcribe"', '"Transcrire"'),
    ],
    "main/details_page_coordinator.h": [
        ('"Details"', '"Détails"'),
    ],
    "main/follow_up_page_coordinator.cpp": [
        ('"Audio only follow-up item."', '"Suivi audio uniquement."'),
        ('"Today"', '"Aujourd\'hui"'),
        ('"No follow-up items available"', '"Aucun élément à suivre"'),
        ('"Follow up"', '"À suivre"'),
    ],
    "main/follow_up_page_runtime.cpp": [
        ('"Follow up"', '"À suivre"'),
        ('"Play recording"', '"Écouter"'),
        ('"View details"', '"Voir les détails"'),
        ('"Complete follow-up"', '"Terminer le suivi"'),
        ('"Delete"', '"Supprimer"'),
        ('"Close"', '"Fermer"'),
    ],
    "main/notes_page_coordinator.cpp": [
        ('"Audio only note."', '"Note audio uniquement."'),
        ('"Today"', '"Aujourd\'hui"'),
        ('"No notes available"', '"Aucune note"'),
    ],
    "main/notes_page_runtime.cpp": [
        ('"Play recording"', '"Écouter"'),
        ('"View details"', '"Voir les détails"'),
        ('"Remove follow-up"', '"Retirer du suivi"'),
        ('"Follow up"', '"Suivre"'),
        ('"Turn to task"', '"Convertir en tâche"'),
        ('"Delete"', '"Supprimer"'),
        ('"Close"', '"Fermer"'),
    ],
    "main/todos_page_coordinator.cpp": [
        ('"Task"', '"Tâche"'),
        ('"Audio only todo."', '"Tâche audio uniquement."'),
        ('"Today"', '"Aujourd\'hui"'),
        ('"No todos available"', '"Aucune tâche"'),
        ('"Todos"', '"Tâches"'),
    ],
    "main/todos_page_runtime.cpp": [
        ('"Todo"', '"Tâche"'),
        ('"Play recording"', '"Écouter"'),
        ('"View details"', '"Voir les détails"'),
        ('"Remove follow-up"', '"Retirer du suivi"'),
        ('"Follow up"', '"Suivre"'),
        ('"Mark incomplete"', '"Marquer non terminée"'),
        ('"Complete"', '"Terminer"'),
        ('"Delete"', '"Supprimer"'),
        ('"Close"', '"Fermer"'),
    ],
    "main/timeline_format.cpp": [
        ('"Today"', '"Aujourd\'hui"'),
        ('"Task"', '"Tâche"'),
        ('"Idea"', '"Idée"'),
    ],
    "main/vibe_check_page_coordinator.cpp": [
        ('"Some thoughts are passing vibes. Drop it, or follow up on what still hits."',
         '"Certaines idées ne font que passer. Jetez-les, ou gardez celles qui comptent encore."'),
        ('"Get the ball rolling! Capture some ideas!"', '"C\'est parti ! Enregistrez quelques idées !"'),
        ('"Audio only note..."', '"Note audio uniquement..."'),
        ('"Today"', '"Aujourd\'hui"'),
        ('"Idea"', '"Idée"'),
        ('"Task"', '"Tâche"'),
        ('"Your ideas"', '"Vos idées"'),
        ('"0/0 ideas"', '"0/0 idées"'),
        ('" ideas"', '" idées"'),
    ],
    "main/vibe_check_page_runtime.cpp": [
        ('"Couldn\'t delete -- try again"', '"Suppression impossible, réessayez"'),
        ('"Couldn\'t follow up -- try again"', '"Suivi impossible, réessayez"'),
    ],
    "main/onboarding_page_coordinator.cpp": [
        ('"Welcome to Folloup"', '"Bienvenue sur Folloup"'),
        ('"Your pocket voice notebook. Capture thoughts out loud and let Folloup keep them organized."',
         '"Votre carnet vocal de poche. Dites vos pensées à voix haute, Folloup les range pour vous."'),
        ('"Capture in a tap"', '"Enregistrer d\'un geste"'),
        ('"Press the mic to record a note, an idea, or a task. Everything is saved straight to the SD "\n'
         '     "card. Double-press to lock the screen."',
         '"Appuyez sur le micro pour enregistrer une note, une idée ou une tâche. Tout est "\n'
         '     "sauvegardé sur la carte SD. Double appui pour verrouiller l\'écran."'),
        ('"Navigate with keys"', '"Naviguer avec les touches"'),
        ('"Key 1 selects, key 2 navigates up, and key 3 navigates down. Hold key 3 to exit certain "\n'
         '     "components."',
         '"La touche 1 valide, la touche 2 monte et la touche 3 descend. Maintenez la touche 3 "\n'
         '     "pour quitter certains écrans."'),
        ('"Sleep & power"', '"Veille et marche/arrêt"'),
        ('"The device sleeps when inactive. Hold keys 1 and 2 to shut it down; press and hold key 1 to "\n'
         '     "turn it on."',
         '"L\'appareil se met en veille s\'il est inactif. Maintenez les touches 1 et 2 pour "\n'
         '     "l\'éteindre ; maintenez la touche 1 pour l\'allumer."'),
        ('"Summaries with Gemini"', '"Résumés avec Gemini"'),
        ('"Connect Gemini and let Folloup transcribe your recordings and summarize your day for you."',
         '"Connectez Gemini : Folloup transcrit vos enregistrements et résume votre journée."'),
        ('"Notes, Todos & Follow-ups"', '"Notes, tâches et suivis"'),
        ('"Recordings are grouped by day. Browse them as Notes, mark tasks as Todos, and pin anything as "\n'
         '     "a follow-up."',
         '"Les enregistrements sont classés par jour. Parcourez vos notes, cochez vos tâches et "\n'
         '     "épinglez ce qui est à suivre."'),
    ],
    "main/overlay_runtime.cpp": [
        ('"Shut down device?"', '"Éteindre l\'appareil ?"'),
        ('"Your device will power off. Do you want to continue?"',
         '"L\'appareil va s\'éteindre. Voulez-vous continuer ?"'),
        ('{"Cancel", "Shut down"}', '{"Annuler", "Éteindre"}'),
        ('"No SD card is inserted. Insert an SD card to continue."',
         '"Aucune carte SD n\'est insérée. Insérez une carte SD pour continuer."'),
        ('"No SD card"', '"Pas de carte SD"'),
        ('"Format SD card?"', '"Formater la carte SD ?"'),
        ('"Formatting the SD card will erase everything on the card."',
         '"Le formatage effacera tout le contenu de la carte SD."'),
        ('{"Cancel", "Format"}', '{"Annuler", "Formater"}'),
        ('"Enabling OTG"', '"Activation de l\'OTG"'),
        ('"Preparing OTG. Please wait..."', '"Préparation de l\'OTG. Patientez..."'),
        ('"OTG mode enabled"', '"Mode OTG activé"'),
        ('"Keep the USB cable connected to your computer. The SD card is "\n'
         '                              "unavailable to the device until you disable OTG."',
         '"Laissez le câble USB branché à l\'ordinateur. La carte SD reste "\n'
         '                              "inaccessible à l\'appareil tant que l\'OTG est actif."'),
        ('"Disable OTG mode"', '"Désactiver l\'OTG"'),
        ('"No USB connection"', '"Pas de connexion USB"'),
        ('"Connect the USB cable to a computer, then try again."',
         '"Branchez le câble USB à un ordinateur, puis réessayez."'),
        ('"OTG failed"', '"Échec de l\'OTG"'),
        ('"There was an error and OTG could not be enabled."',
         '"Une erreur empêche d\'activer l\'OTG."'),
        ('"Formatting SD card"', '"Formatage de la carte SD"'),
        ('"Formatting in progress. Please wait..."', '"Formatage en cours. Patientez..."'),
        ('"Format success"', '"Formatage réussi"'),
        ('"The SD card was formatted successfully."', '"La carte SD a bien été formatée."'),
        ('"Format failed"', '"Échec du formatage"'),
        ('"There was an error and the SD card could not be formatted."',
         '"Une erreur empêche de formater la carte SD."'),
    ],
    "main/page_input_runtime.cpp": [
        ('"Finish the recording first"', '"Terminez d\'abord l\'enregistrement"'),
    ],
    "main/settings_page_coordinator.cpp": [
        ('"Settings"', '"Réglages"'),
        ('"WiFi"', '"Wi-Fi"'),
        ('"Access Point"', '"Point d\'accès"'),
        ('"%.1f GB free"', '"%.1f Go libres"'),
        ('"%.1f MB free"', '"%.1f Mo libres"'),
        ('"%.1f KB free"', '"%.1f Ko libres"'),
        ('"%llu B free"', '"%llu o libres"'),
        ('"Enable OTG"', '"Activer l\'OTG"'),
        ('"Disable OTG"', '"Quitter l\'OTG"'),
        ('"Enabling OTG"', '"Activation…"'),
        ('"Disabling OTG"', '"Arrêt de l\'OTG"'),
        ('"Format SD"', '"Formater la SD"'),
        ('"Formatting SD"', '"Formatage SD"'),
        ('"Manual"', '"Guide"'),
    ],
    "main/summarize_page_coordinator.cpp": [
        ('"Connect to Gemini for summaries"', '"Connectez Gemini pour les résumés"'),
        ('"Summarize your thoughts"', '"Résumez vos pensées"'),
        ('"Todos"', '"Tâches"'),
        ('"Get summary"', '"Résumer"'),
    ],
    "main/time_page_coordinator.cpp": [
        ('"Timezone"', '"Fuseau horaire"'),
        ('"Select timezone"', '"Choisir le fuseau"'),
        ('"HR"', '"H"'),
        ('"DD"', '"JJ"'),
        ('"YYYY"', '"AAAA"'),
        ('"Sync & Save"', '"Enregistrer"'),
    ],
    "main/time_page_runtime.cpp": [
        ('"Time saved"', '"Heure enregistrée"'),
        ('"Couldn\'t save time"', '"Heure non enregistrée"'),
        ('"Select timezone"', '"Choisir le fuseau"'),
    ],
    "main/wifi_page_coordinator.cpp": [
        ('"Password"', '"Mot de passe"'),
        ('"Enter password"', '"Saisir le mot de passe"'),
        ('"WiFi Setup"', '"Réglage Wi-Fi"'),
        ('"Scan"', '"Rechercher"'),
        ('"Disconnect"', '"Déconnecter"'),
        ('"Connect"', '"Connecter"'),
    ],
    "components/epaper_ui/dashboard_page.cpp": [
        ('"Follow up"', '"À suivre"'),
        ('"Vibe check"', '"Tri des idées"'),
        ('"Summarize"', '"Résumer"'),
        ('"Todos"', '"Tâches"'),
    ],
    "components/epaper_ui/include/epaper_ui/summarize_page.h": [
        ('"Summarize"', '"Résumer"'),
    ],
    "components/epaper_ui/include/epaper_ui/todos_page.h": [
        ('"Todos"', '"Tâches"'),
    ],
    "components/epaper_ui/include/epaper_ui/carousel.h": [
        ('"Close"', '"Fermer"'),
    ],
    "components/epaper_ui/keyboard_layout.cpp": [
        ('"Done"', '"OK"'),
        ('"Join"', '"Connecter"'),
        ('"Save"', '"Valider"'),
        ('"Next"', '"Suivant"'),
        ('"Shift"', '"Maj"'),
        ('"Bksp"', '"Effacer"'),
        ('"Space"', '"Espace"'),
    ],
    "components/epaper_ui/settings_page.cpp": [
    ],
    "components/epaper_ui/include/epaper_ui/follow_up_page.h": [
        ('"Follow up"', '"À suivre"'),
    ],
    "components/epaper_ui/include/epaper_ui/vibe_check_page.h": [
        ('"Vibe check"', '"Tri des idées"'),
    ],
    "components/epaper_ui/include/epaper_ui/time_page.h": [
        ('"Time setting"', '"Réglage de l\'heure"'),
        ('"Set manual time"', '"Régler l\'heure à la main"'),
    ],
    "components/epaper_ui/include/epaper_ui/wifi_page.h": [
        ('"WiFi Setup"', '"Réglage Wi-Fi"'),
    ],
    "components/epaper_ui/network_list.cpp": [
        ('"No networks found"', '"Aucun réseau trouvé"'),
        ('"No WiFi networks found"', '"Aucun réseau Wi-Fi trouvé"'),
        ('"Scanning for networks..."', '"Recherche des réseaux..."'),
    ],
    "components/epaper_ui/sd_status.cpp": [
        ('"Ext storage"', '"Stockage ext."'),
        ('"No SD card"', '"Pas de carte SD"'),
    ],
    "components/epaper_ui/sticky_note.cpp": [
        ('" follow ups"', '" à suivre"'),
    ],
    "components/epaper_ui/welcome_message.cpp": [
        ('"What\'s on your mind?"', '"À quoi pensez-vous ?"'),
        ('"Let\'s jump back in!"', '"On s\'y remet !"'),
        ('"Got a cool idea?"', '"Une bonne idée ?"'),
        ('"Capture that thought!"', '"Notez cette pensée !"'),
        ('"What\'s the plan?"', '"Quel est le programme ?"'),
    ],
    "components/recording_session_service/recording_session_service.cpp": [
        ('"Hold POWER to record"', '"Maintenez POWER pour enregistrer"'),
        ('"Keep holding to record"', '"Maintenez pour enregistrer"'),
        ('"Recording"', '"Enregistrement"'),
        ('"Starting recording"', '"Début de l\'enregistrement"'),
        ('"Finishing recording"', '"Fin de l\'enregistrement"'),
        ('"Playing back"', '"Lecture"'),
        ('"Choose recording type"', '"Choisir le type"'),
        ('"Saving recording"', '"Sauvegarde en cours"'),
        ('"Transcribing recording"', '"Transcription en cours"'),
        ('"Recording saved without transcription"', '"Enregistré sans transcription"'),
        ('"Recording discarded"', '"Enregistrement supprimé"'),
        ('.label_text = "Task"', '.label_text = "Tâche"'),
        ('.label_text = "Idea"', '.label_text = "Idée"'),
        ('.label_text = "Discard"', '.label_text = "Jeter"'),
        ('"Recording too short"', '"Enregistrement trop court"'),
        ('"No speech detected"', '"Aucune voix détectée"'),
        ('"Unlock to record"', '"Déverrouillez pour enregistrer"'),
        ('"Close the current dialog"', '"Fermez la fenêtre en cours"'),
        ('"Wait for SD activity to finish"', '"Attendez la fin de l\'accès à la SD"'),
        ('"Recorder unavailable"', '"Enregistreur indisponible"'),
        ('"Wait for transcription to finish"', '"Attendez la fin de la transcription"'),
        ('"Preparing recording"', '"Préparation de l\'enregistrement"'),
        ('"Couldn\'t load recording audio"', '"Audio de l\'enregistrement illisible"'),
        ('"Transcription unavailable"', '"Transcription indisponible"'),
        ('"Recording failed to start"', '"L\'enregistrement n\'a pas pu démarrer"'),
        ('"Save failed"', '"Échec de la sauvegarde"'),
        ('"Transcript saved to SD"', '"Transcription enregistrée"'),
        ('"Transcription failed"', '"Échec de la transcription"'),
    ],
    "components/transcription_service/transcription_service.cpp": [
        ('"Transcription failed"', '"Échec de la transcription"'),
        ('"Transcript ready"', '"Transcription prête"'),
        ('"Gemini ready for transcription"', '"Gemini prêt pour la transcription"'),
        ('"Gemini transcription unavailable"', '"Transcription Gemini indisponible"'),
        ('"Transcription already running"', '"Transcription déjà en cours"'),
        ('"A transcription request is already running"', '"Une transcription est déjà en cours"'),
        ('"Transcription unavailable"', '"Transcription indisponible"'),
        ('"Gemini is not ready yet"', '"Gemini n\'est pas encore prêt"'),
        ('"Transcribing recording"', '"Transcription en cours"'),
    ],
    "components/recording_archive_service/recording_archive_service.cpp": [
        ('"Recording saved with metadata issue"', '"Enregistré, mais infos incomplètes"'),
        ('"Recording saved"', '"Enregistrement sauvegardé"'),
        ('"Transcript save failed"', '"Échec de la sauvegarde de la transcription"'),
        ('"Transcript ready"', '"Transcription prête"'),
    ],
    "components/summary_service/summary_service.cpp": [
        ('std::string(SegmentLabelForKind(kind)) + " summary updated"',
         'std::string("Résumé des ") + FrenchSegmentLabel(kind) + " mis à jour"'),
        ('std::string("Unable to summarize ") + SegmentLabelForKind(kind)',
         'std::string("Impossible de résumer les ") + FrenchSegmentLabel(kind)'),
        ('std::string("Summarizing ") + SegmentLabelForKind(kind)',
         'std::string("Résumé des ") + FrenchSegmentLabel(kind) + " en cours"'),
        ('"Gemini is not connected"', '"Gemini n\'est pas connecté"'),
        ('"Gemini is not configured"', '"Gemini n\'est pas configuré"'),
        ('"Couldn\'t read recordings from SD"', '"Lecture de la carte SD impossible"'),
        ('"No transcribed recordings are available for this summary yet"',
         '"Aucun enregistrement transcrit pour ce résumé"'),
        ('"Unable to save summary to SD card"', '"Impossible d\'enregistrer le résumé sur la SD"'),
        ('"Unable to queue summary request"', '"Impossible de lancer le résumé"'),
        ('const char* SegmentLabelForKind(SummaryKind kind)\n',
         '// Libellé français utilisé dans les messages affichés (« notes » ou « tâches »).\n'
         'const char* FrenchSegmentLabel(SummaryKind kind)\n'
         '{\n'
         '    return kind == SummaryKind::kTodos ? "tâches" : "notes";\n'
         '}\n'
         '\n'
         'const char* SegmentLabelForKind(SummaryKind kind)\n'),
    ],
}


def main(argv: list[str]) -> int:
    check_only = "--check" in argv
    pending: dict[Path, str] = {}
    errors: list[str] = []
    total = 0

    for rel, pairs in TRANSLATIONS.items():
        path = ROOT / rel
        raw = path.read_bytes().decode("utf-8")
        crlf = "\r\n" in raw
        text = raw.replace("\r\n", "\n")
        for old, new in pairs:
            if old in new and new in text:
                continue  # ajout déjà fait (le nouveau texte contient l'ancien)
            count = text.count(old)
            if count == 0:
                if text.count(new) > 0:
                    continue  # déjà traduit
                errors.append(f"{rel}: introuvable : {old[:70]}")
                continue
            text = text.replace(old, new)
            total += count
        if crlf:
            text = text.replace("\n", "\r\n")
        if text != raw:
            pending[path] = text

    if errors:
        sys.stderr.write("Traduction annulée, rien n'a été écrit :\n  " + "\n  ".join(errors) + "\n")
        return 1

    if not check_only:
        for path, text in pending.items():
            path.write_bytes(text.encode("utf-8"))
    print(f"{total} remplacements dans {len(pending)} fichiers" + (" (vérification seule)" if check_only else ""))
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
