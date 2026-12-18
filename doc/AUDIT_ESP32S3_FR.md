# ESP-Miner v3.0.3-bdlglua — audit du 18 décembre 2026

La compilation utilise ESP-IDF 6.1, une cible ESP32-S3 avec flash de 16 Mio et les partitions du dépôt. Les changements locaux déjà présents ont été conservés. Le modèle physique et les réglages NVS de la carte restent à confirmer. Aucun flash effectué.

## Refonte AxeOS et seuils thermiques v3.0.6-bdlglua

L'image précédente (v3.0.5) est conservée dans `build-optimized/previous-oc/`. Installer **esp-miner.bin en premier**, attendre le redémarrage, puis **www.bin**. Les deux versions affichées doivent être v3.0.6-bdlglua.

- **Interface** — nouveau tableau de bord : cartes hashrate, efficacité, shares et meilleure difficulté, graphique double axe, moyennes 1 min / 10 min / 1 h, jauge de refroidissement, alimentation et en-tête de bloc. Mise en page vérifiée de 320 à 1 440 px de large avec les mesures réelles du Gamma 601. Unités harmonisées (kH/s, MH/s, GH/s, TH/s). L'écran de mise à jour indique l'ordre d'installation des deux fichiers.
- **Poids** — `moment` et `chartjs-adapter-moment` sont remplacés par `Intl.DateTimeFormat`. Le contenu de `www.bin` passe de 952 320 à 914 944 octets occupés, soit −37 Kio. Les styles de mise en page du tableau de bord sont dans `src/app/components/home/_dashboard.scss`, chargé globalement sous `.layout-main app-home`. Chaque composant respecte ainsi le budget de 2 Ko, sans avertissement de compilation.
- **Graphique** — un seul point d'historique ne fait plus s'étendre l'axe du temps sur des années. Une puissance maximale nulle ne provoque plus de division par zéro. Les graduations s'affichent toujours avec un point décimal (`1.32 TH/s`), comme le reste de l'interface, quelle que soit la langue du navigateur.
- **Seuils thermiques** — les limites de coupure d'origine sont conservées : ASIC 75 °C, régulateur 105 °C (`main/thermal/thermal_limits.h`). Le ventilateur passe à 100 % dès 70 °C pour l'ASIC ou 95 °C pour le régulateur, avec une hystérésis de 3 °C et 5 °C. Une sonde absente ou un échec de commande du ventilateur force aussi la vitesse maximale au lieu d'arrêter le firmware. La jauge AxeOS du régulateur s'arrêtait à 120 °C. Elle suit désormais les seuils réels du firmware.

Vérifications : 75 tests AxeOS, les dix scripts `tools/test_*.py` et les six tests unitaires de `tools/ci/host-tests.sh`, contrôle esptool (somme et hachage valides) et régénération SPIFFS identique octet par octet. La v3.0.6 n'a pas encore été installée sur le matériel. Pendant le test du rendu, le mineur en v3.0.3 affichait 65,9 °C sur l'ASIC et 76 °C sur le régulateur.

## Overclocking et robustesse v3.0.5-bdlglua

- Changements de fréquence et de tension par paliers, dans l'ordre sûr : la tension monte avant toute hausse de fréquence et ne baisse qu'une fois la rampe de fréquence réussie.
- Après une surchauffe, la reprise utilise la fréquence enregistrée au lieu de l'ancienne valeur en mémoire. Une erreur du régulateur n'est plus enregistrée comme une réussite.
- Les valeurs de fréquence et de tension invalides reviennent aux préréglages de la carte (`main/power/asic_limits.h`).
- Les écritures série incomplètes vers l'ASIC et les échecs de commande du ventilateur sont détectés.
- AxeOS : un lien contenant `?oc` ne peut plus enregistrer l'overclocking sur un autre mineur. La désactivation de l'overclocking restaure les paramètres d'origine.

## Correctif OTA v3.0.4-bdlglua

Les résultats v3.0.3 ci-dessous décrivent les compilations antérieures. L’image immédiatement précédente est conservée dans `build-optimized/previous-ram/`. Les deux nouvelles images se trouvent dans `build-optimized/`.

Pour bénéficier du correctif dès la première mise à jour, installer **esp-miner.bin en premier** dans Update → Firmware. Attendre le redémarrage et vérifier que System affiche le firmware v3.0.4-bdlglua. Installer ensuite **www.bin** dans Update → AxeOS. Attendre la confirmation et le rechargement. Les deux versions affichées doivent être v3.0.4-bdlglua.

Le serveur reçoit toute l’image web en PSRAM avant de démonter SPIFFS. Il contrôle sa taille, les marqueurs de blocs et la présence des entrées de la page d’accueil et de version. Il relit chaque bloc écrit, remonte le volume et contrôle la lecture de la page et de la version. La comparaison garantit que les octets écrits correspondent aux données reçues. Elle ne vérifie pas la signature du fournisseur.

Une mémoire externe insuffisante ou une interruption pendant la réception laisse la partition intacte. Une coupure électrique pendant l’effacement ou l’écriture peut encore endommager cette partition unique. Dans ce cas, ouvrir `/recovery` sur le mineur et renvoyer `www.bin` avec une alimentation stable. La page de récupération est intégrée au firmware.

Vérifications sur ordinateur effectuées avec la bibliothèque SPIFFS d’ESP-IDF 6.1 et les images réelles. Après démontage et remontage, la page passe de `main-H5TLA3QJ.js` à `main-NILSQYT4.js`. Les tests du gestionnaire HTTP utilisent une flash simulée. La mise à jour v3.0.4 n’a pas été effectuée sur le matériel.

## Priorités restantes

1. **Élevée — accès aux mises à jour.** Dans main/http_server/http_server.c, les routes OTA et WWW filtrent le réseau et le mode Wi-Fi sans authentifier l'administrateur. Une machine du LAN autorisé peut remplacer le logiciel. Secure Boot et le chiffrement flash sont désactivés dans cette configuration. Isoler l'interface sur un réseau d'administration et limiter les clients autorisés. Prévoir une authentification et une chaîne de signature avec gestion des clés avant un déploiement sur réseau partagé. Aucune clé ni eFuse modifiée.
2. **Moyenne — interruption de la mise à jour web.** La partition SPIFFS est unique. Une coupure électrique après le premier effacement peut imposer une restauration de www.bin. Une véritable mise à jour atomique demanderait du stockage supplémentaire ou une modification du partitionnement.
3. **À valider sur carte.** Tester le démarrage, la récupération après coupure, les transferts HTTP fragmentés, la stabilité thermique, les reconnexions et les shares acceptées par unité de temps à fréquence et tension identiques. Les tests hôte ne mesurent ni les TH/s ni les performances du code Xtensa.

## Correctifs et portée

- HTTP et OTA — longueurs contrôlées avant écriture, lecture bornée des fragments, rejet des images WWW de taille incorrecte, arrêt sur erreur réseau et libération du contexte OTA. Le thème vérifie le réseau et les types JSON.
- Stratum — rejet des cibles nulles, négatives ou trop grandes. Calcul par exposant binaire. Les morceaux de coinbase sont décodés avec contrôle du format. Le chemin historique remplace un tableau de pile de taille variable par une allocation contrôlée.
- BM1370 — cache des blocs SHA-256 complets avant extranonce2. Pour un préfixe de 160 octets, deux compressions sont réutilisées par travail après préparation. Coût supplémentaire de 32 octets par modèle. Le gain dépend des données du pool. Aucun changement de tension, fréquence ou seuil de partage.
- Rust sans allocation pour le décodage du modèle, Zig 0.17.1 via son backend C pour les cibles compactes, instructions EXTUI pour les octets du condensat. Les symboles et instructions ont été vérifiés dans l'ELF. Le chemin C reste disponible sans Zig. Les tests hôte C utilisent ce chemin.

## Vérifications

Les sept scripts tools/test_*.py ont réussi, avec notamment ASan/UBSan, les vecteurs SHA-256 et RIPEMD-160, les comparaisons à mbedTLS, les tâches BM1370 avec et sans blocs réutilisables, Stratum, NVS et journaux. Les dix tests Rust toutes fonctionnalités, Clippy, rustfmt et le test Zig ont réussi. npm audit a signalé zéro vulnérabilité connue. Gitleaks n'a trouvé aucun secret dans le flux des sources analysées. L'audit reste ciblé. Il ne couvre pas exhaustivement les dépendances natives, le matériel ou chaque chemin HTTP. L'éditeur de liens signale une section .note.GNU-stack absente dans _sqrtf.o de la chaîne de compilation.

Pour reconstruire dans cet environnement, charger ~/.espressif/v6.1/esp-idf/export.sh puis exécuter `idf.py -B build-optimized build`. Les fichiers livrés sont dans build-optimized. Vérifier leurs empreintes depuis ce dossier avec `sha256sum -c SHA256SUMS`. La somme de contrôle et le hachage interne du firmware sont valides selon esptool. La régénération SPIFFS est identique octet par octet. Ces contrôles ne prouvent pas l'authenticité d'une image tierce.

## Mémoire et fluidité — deuxième compilation du 18 décembre 2026

Mesures de l'éditeur de liens avec ESP-IDF 6.1 sur ESP32-S3. L'image précédente et sa carte mémoire sont conservées dans `build-optimized/previous/`. Les deux compilations gardent le même numéro de version. Les empreintes SHA-256 permettent de les distinguer.

| Mesure en octets | Avant | Après | Écart |
| --- | ---: | ---: | ---: |
| Mémoire interne partagée (DIRAM) occupée au chargement | 160 014 | 143 630 | −16 384 |
| Dont données internes non initialisées (.bss) | 46 864 | 30 480 | −16 384 |
| PSRAM statique | 15 948 | 28 236 | +12 288 |
| Firmware esp-miner.bin | 1 592 800 | 1 592 128 | −672 |

Le suivi des 1 024 requêtes Stratum conserve ses horodatages sur 64 bits. Deux tableaux en PSRAM remplacent les structures avec remplissage. Le tampon HTTP de 10 Kio est alloué de préférence en PSRAM, avec repli possible en mémoire interne. Ce dernier effet dynamique est exclu du tableau.

L'historique de 720 lignes et 18 valeurs par ligne est envoyé par morceaux dans le tampon HTTP existant. L'ancienne construction conservait jusqu'à 13 680 objets cJSON pour les lignes et leurs valeurs, en plus de la chaîne sérialisée. La nouvelle version ne construit plus cet arbre. Un test sur ordinateur vérifie les 720 lignes, l'ordre des colonnes, les valeurs non finies et une déconnexion.

Le moniteur de hashrate attend la disponibilité de la PSRAM en cas d'échec d'allocation. La tâche de diffusion des journaux bloque sur sa file au repos. Les messages entrants du WebSocket de journalisation sont limités à 256 octets. L'écran évite de réécrire une difficulté inchangée et lit le signal Wi-Fi toutes les cinq secondes. AxeOS évite de conserver une seconde copie de l'historique pour la relecture RxJS et ne déclenche le défilement qu'à l'arrivée de journaux visibles.

### Contrôle en fonctionnement

Dans AxeOS, ouvrir System et relever la mémoire interne libre, son minimum et le plus grand bloc disponible avant et après le chargement du tableau de bord et des journaux. Les deux nouveaux champs de `/api/system/info` sont `minFreeHeapInternal` et `largestBlockInternal`. Ils concernent la mémoire interne adressable par octet. Le minimum additionne les minima des différentes régions depuis le démarrage. Il peut baisser sans fuite. Comparer surtout la mémoire libre et le plus grand bloc après plusieurs cycles identiques au repos.

Le tableau ne mesure ni les piles FreeRTOS à leur maximum, ni les allocations dynamiques Wi-Fi/TLS, ni les temps de réponse sur le mineur. La taille des piles et les réglages électriques ont été conservés.
