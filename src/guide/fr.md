# Guide d'utilisation de LXPlot

LXPlot dessine des plans de feux : l'implantation vue de dessus, de face et de côté, en 3D, avec son patch, sa structure et ses charges, et les imprime en PDF. Les types de projecteurs viennent de fichiers GDTF ; les scènes s'échangent avec les consoles en MVR.

Ce guide fait le tour de l'application. La touche **?** liste tous les raccourcis.

## La fenêtre

- **Les onglets du haut** : **Plot** (le plan sur lequel on dessine, ou l'une de ses vues), **3D**, **Preview** (les feuilles telles qu'elles s'impriment), **Patch** (la liste de patch) et les quatre vues ensemble (**4**). **Tab** passe de l'un à l'autre ; recliquer sur **Plot**, ou **Maj+Tab**, passe à sa vue suivante, et un clic droit dessus les liste.
- **À gauche**, la bibliothèque de projecteurs, par fabricant. Choisis un type, puis appuie sur **Espace** sur le plan pour en accrocher un sous le pointeur, ou fais-le glisser.
- **À droite**, l'inspecteur : ce qui est sélectionné, avec tout ce qu'on peut y changer. Sans sélection, il montre le plan lui-même : son titre, son lieu et ses contacts.
- **Open, Recent, Save, Save as…, Export** sont en haut à droite. L'engrenage (⚙) ouvre ce guide, sa langue et la version.
- Toute modification s'annule avec **Ctrl+Z** et se rétablit avec **Ctrl+Maj+Z**.

## La bibliothèque de projecteurs

- Les types de projecteurs sont des fichiers GDTF. Ajoute-les depuis un fichier, ou depuis **GDTF Share** avec ton compte : sa fenêtre cherche sur le site et télécharge les fichiers. **Cocher les dernières des fabricants** coche d'un coup la dernière révision publiée par chaque fabricant de tous les types que tu n'as pas encore (environ 4 400 fichiers, 7,4 Go), puis **Télécharger** les récupère l'un après l'autre.
- La même fenêtre liste les révisions plus récentes des types que tu as et les télécharge ; les plans qui utilisaient les anciennes passent sur les nouvelles.
- **Une bibliothèque externe** est un dossier de fichiers .gdtf consulté sans y être rangé, un catalogue entier par exemple : **⋯ > Bibliothèque externe…** le choisit, et les boutons au-dessus de la recherche passent de **Bibliothèque** à **Externe**. Un type accroché, ou choisi pour remplacer, depuis celle-ci est d'abord copié dans la bibliothèque ; un clic droit, **Copier dans la bibliothèque**, le copie sans l'accrocher. Son dossier n'est jamais modifié.
- **Seulement les types avec une forme 3D**, sous la recherche, masque ceux dont le fichier n'a pas de forme 3D (dessinés comme une boîte estimée).
- Des projecteurs traditionnels sont fournis comme types Generic : PAR 64, découpes, PC et blinders.
- Une scène MVR ouverte ajoute ses types de projecteurs à la bibliothèque.
- Un clic droit sur un type le place, ou le supprime de la bibliothèque (pas tant que le plan ouvert l'utilise).
- Un type sans modèle 3D reçoit un corps simple à sa taille, et la bibliothèque l'indique (« no 3D shape »).

## Dessiner l'implantation

- **P** dessine une perche : un clic à chaque bout. Avec une série de truss choisie dans le panneau sous le plan, chaque clic pose une longueur, accrochée au bout de la précédente ; le panneau propose aussi les angles de la série. **R** tourne une longueur libre, **Échap** arrête.
- Une perche devient un truss quand tu choisis sa série dans l'inspecteur. L'inspecteur indique alors les longueurs à prévoir, leur poids et les kits de jonction.
- **Pieds** (Draw, Stand) : un tube sur une embase ronde, posé d'un clic. Un projecteur posé dessus tient debout à son sommet.
- **S** dessine des formes : rectangles, ellipses, lignes, flèches, boîtes (praticables et décors, avec une hauteur) et pendrillons. Une boîte cochée **Stage** est un plateau : ce qu'on pose au-dessus se tient dessus.
- **M** pose un mètre ruban.
- **Maj+M** active ou coupe l'aimant : avec lui, ce que tu dessines ou déplaces s'accroche à ce qui est proche.
- **Make its middle the 0**, sur une boîte, décale tout le plan pour que le milieu du plateau soit en X 0, Y 0.

## Placer les projecteurs

- Choisis un type dans la bibliothèque, puis **Espace** l'accroche sous le pointeur : sur la perche ou la membrure de truss à cet endroit, ou posé au sol à l'écart.
- Avec **Alt** (ou **AltGr**), le projecteur va sur la membrure sous le pointeur, celle du haut sur un truss carré.
- Un projecteur glissé se déplace le long de sa perche, sur une autre ou au sol. En 3D on le glisse aussi ; **Maj** le monte et le descend.
- L'inspecteur règle son mode, son nom, son Fixture ID, son unité, son univers et son adresse, sa couleur, sa gélatine et son usage, sa position exacte et son orientation.
- **Copier, couper, coller** (Ctrl+C, Ctrl+X, Ctrl+V) emportent les perches avec leurs projecteurs. Les copies arrivent sous le pointeur, sans numéro ni patch.

## Sélection et groupes

- Un clic sélectionne ; **Maj** ou **Ctrl** ajoute à la sélection ou en retire. Un cadre tiré sur le plan sélectionne tout ce qu'il couvre.
- **T** sélectionne tous les projecteurs du même type que ceux sélectionnés.
- **Ctrl+G** groupe la sélection ; un clic sur n'importe quelle partie prend alors tout le groupe. Les groupes se groupent : Ctrl+G sur des groupes les met, chacun entier, dans un nouveau.
- **Ctrl+Maj+G** retire un niveau de groupe.
- **Alt+clic** prend un seul élément de son groupe.
- **Alt+G** (ou AltGr+G) parcourt un groupe de groupes : on y entre, puis on passe à chaque groupe et projecteur ; **Alt+Maj+G** remonte. L'inspecteur montre où l'on est (« Group 1 › spot truss »), chaque niveau à un clic, et ce qu'il contient.
- Un groupe se nomme dans l'inspecteur (**Group name**). Son nom apparaît dans la liste de patch, le rapport et le MVR.
- Les projecteurs pris par un groupe ou un cadre arrivent dans l'ordre de leurs Fixture ID.

## Calques et couleurs

- **Les calques** (le panneau près du plan) classent projecteurs, perches et formes. Ce qui est nouveau va dans le calque courant.
- Un calque masqué disparaît du plan, de la 3D et du PDF : on peut ainsi imprimer chaque calque seul. **Alt+clic** sur l'œil d'un calque l'affiche seul ; à nouveau, les affiche tous.
- Un projecteur, une perche, une forme ou un calque peut avoir une **couleur** : sur le plan et le PDF, le projecteur est cerné de cette couleur et rempli d'une teinte plus claire ; en 3D, son corps et son faisceau la prennent.

## Le plan de la salle (DWG, DXF, PDF)

- **Dessins +** (au-dessus des calques), ou **Ouvrir**, pose le **DXF** ou le **DWG** d'une salle sous le plan : dessiné en gris sous tout le reste, sur le plan, dans le PDF et au sol de la vue 3D, sans jamais être pris ou déplacé par un clic. Un DWG est converti en DXF par **ODA File Converter** ou par **dwg2dxf** de LibreDWG, celui qui est installé ; sans l'un ni l'autre, enregistrez le dessin en DXF.
- Sa fenêtre (un clic sur son nom) règle les **unités** du dessin (celles du fichier, sinon devinées d'après sa taille : vérifiez une distance connue au mètre), où tombe son 0 et de combien il est **tourné**, ses propres couleurs ou le gris, et lesquels de **ses calques** sont affichés.
- **Choisir le 0 du plan sur le dessin…** : un clic sur un de ses points (le milieu du nez de scène, par exemple) déplace le dessin pour que ce point soit le 0 du plan. L'aimant s'accroche à ses coins et à ses extrémités de lignes, pour cela comme pour dessiner perches et formes par-dessus.
- **Prendre sur le dessin…** : cliquez un trait ou un contour du dessin, ou un trait, un rectangle ou une ellipse tracés sur le plan, ou glissez un cadre autour de plusieurs (tous ceux entièrement dedans sont pris) (**Maj+clic** ou **Maj+glisser** en prend plusieurs, et **En faire un seul** les réunit en un élément : l'arc d'une porte et son battant dessinés à part deviennent une porte, découpée dans le mur où elle se trouve ; un tracé est remplacé par ce qu'il devient ; un trait ou une forme tracés sur le plan, sélectionnés, affichent **Devient** dans leur inspecteur : un clic en fait une perche, un mur, une crash barrière, un pendrillon, une porte, un volume, un sub ou un line array à sa place, **Avec ses réglages…** ouvre ce panneau), puis choisissez dans le panneau ce qu'il devient, chacun avec ses réglages : un **volume** du contour (une scène, un praticable ; dessous et hauteur, une scène si la case est cochée), un **mur** le long du trait ou autour du contour (épaisseur, hauteur), une **crash barrière**, des **subs** (au-dessus d'un trait ou d'un contour : le modèle, combien de haut), un **line array** (au-dessus d'un trait ou d'un contour, en travers, face au public : les enceintes du fabricant, combien et le haut du bumper), une **porte** (d'un trait droit ou de l'arc d'ouverture d'une porte : elle ouvre le mur où elle se trouve, un linteau laissé au-dessus), un **pendrillon** (un trait, une vague ou un zigzag, d'un bout à l'autre ; il pend de la perche au-dessus) ou une **perche**. Le rôle d'une boîte se change ensuite dans l'inspecteur, et le sens d'ouverture d'une porte s'inverse. Un trait dessiné en plusieurs morceaux donne un seul mur, sans jointures visibles en 3D ; des murs déjà posés en morceaux se réunissent en les sélectionnant puis **Unir les murs alignés** dans l'inspecteur.
- **Line arrays** : enceintes L-Acoustics (K1, K2, K3, Kara II, Kiva II) et d&b (GSL, KSL, J, V, Y) accrochées sous leur bumper. Dans l'inspecteur : les enceintes, combien, le haut du bumper et son site (penché vers l'avant), et l'angle entre chaque enceinte et la suivante, parmi ceux que permet son accroche. Il pend en J comme en vrai, dans les élévations, en 3D et en pointillés vu de dessus, une flèche dans le sens où il regarde ; sa longueur, la hauteur de son bas et son poids (enceintes et bumper) sont affichés. Sous une structure, il compte dans ses charges, son poids là où le bumper est accroché. Les poids sont ceux publiés par les fabricants ; un bumper marqué estimé doit recevoir son poids réel, d'après son manuel d'accroche.
- **Subs** : enceintes L-Acoustics (K1-SB, KS28, SB28, KS21, SB18) et d&b (SL-SUB, KSL-SUB, J-SUB, B22-SUB, V-SUB), côte à côte et empilées jusqu'à quatre de haut. Pris sur le dessin, les éléments qui se touchent font un seul bloc, avec autant de subs côte à côte qu'il en tient, face au public. Dans l'inspecteur : les enceintes, combien côte à côte et de haut, et **Cardio** (empilés, le deuxième en partant du sol de chaque pile est retourné ; sur un seul niveau, un sur trois le long de la ligne) ; un sub cardio d&b a son propre haut-parleur arrière. **Accrochés** (tous sauf le B22-SUB) les pend en une colonne sous leur bumper, comme un line array : combien, le haut du bumper, son site, les angles que permet leur accroche, cardio (le troisième de chaque groupe de quatre en partant du haut est retourné), et leur poids dans les charges de la structure au-dessus ; décoché, ils reviennent au sol. Affichés vus de dessus avec une flèche dans le sens où chacun tire, en 3D avec leurs grilles, et leur poids.
- **Crash barrières** : dessinées en 3D en éléments d'acier d'un mètre : la plaque au sol où se tient le public, le panneau et sa main courante, les jambes de force. Le public est du côté de la régie ; **Public de l'autre côté** dans l'inspecteur les retourne.
- Les murs vont **à l'extérieur du trait**, centrés dessus ou **à l'intérieur** (pour un trait ouvert : d'un côté ou de l'autre ; pointer **Mur** montre en pointillés où ils iront). Des traits pris ensemble qui se rejoignent bout à bout font un seul tracé : une pièce dessinée trait par trait a donc un extérieur. Les murs qui se rejoignent par leurs bouts sont **coupés en onglet**, celui qui finit contre le flanc d'un autre **s'arrête sur sa face**, y compris avec les murs déjà posés ; une porte garde l'angle du morceau qu'elle laisse, et le linteau au-dessus est dessiné en pointillés.
- Le dessin est gardé dans le fichier du plan, chacun de ses blocs une seule fois : un plan avec toute une salle dessous reste léger.
- Un **PDF** marche aussi, s'il est dessiné en traits (un plan imprimé en PDF depuis un logiciel de DAO) et non scanné : ses traits sont rangés par les calques du PDF, ou par couleur s'il n'en a pas. Un PDF ne dit pas la taille de la salle : donnez son **échelle** (1:100, 1:50…) dans sa fenêtre, ou **Le mettre à l'échelle d'une longueur connue…** : cliquez les deux bouts d'une règle, d'une cote ou d'un mur, puis tapez sa vraie longueur.
- **Créer…** à côté d'un de ses calques prend d'un coup tous les traits de ce calque, puis on choisit ce qu'ils deviennent, comme avec **Prendre sur le dessin…** : murs, crash barrières, pendrillons, volumes, portes, subs, line array ou perches.
- Le bouton **Perches** à côté d'un de ses calques pose d'un coup une perche sur chaque trait droit d'1 m ou plus de ce calque, numérotées du bas du dessin vers le haut ; les traits qui ont déjà leur perche sont laissés.

## Déplacer, tourner, aligner

- Ce qui est sélectionné se déplace en le glissant, ou avec les flèches.
- **R** tourne dans la vue sous le pointeur : autour de la verticale sur le plan, autour des autres axes dans les vues de face et de côté. Un groupe, ou un truss avec ses projecteurs, tourne d'un bloc autour de son milieu.
- **X**, **Y** et **Z** alignent la sélection en largeur, en profondeur ou en hauteur.
- **Maj+D** répartit régulièrement les projecteurs sélectionnés entre deux clics, sur le plan ou dans la vue de face ou de côté.
- L'inspecteur place tout à un X (largeur), un Y (profondeur) et un Z (hauteur) exacts. Ses champs numériques se règlent avec les flèches ou la molette, par dix avec Maj.
- Les truss peuvent être inclinés, tourner sur leur longueur ou se dresser en tours ; leurs projecteurs suivent, sauf s'ils doivent garder leur pointage.

## Vues et 3D

- **4** montre ensemble le plan, la face (depuis le public), le côté (depuis jardin) et la 3D. Dans les vues de face et de côté, un glisser déplace en largeur et en hauteur : une perche change de hauteur et emporte ses projecteurs.
- **F** cadre toutes les vues sur ce qui est dessiné.
- En **3D**, **C** passe d'un point de vue à l'autre : dessus, face, côté, trois quarts.
- Un plan avec des structures inclinées les montre **telles qu'elles pendent** ou **à plat** (Maj+F), comme on les assemble au sol.
- **Simuler** (O) allume l'implantation d'après ses fichiers GDTF : le programmeur à côté règle intensité, pan, tilt, couleur, gobo, zoom et strobe des projecteurs sélectionnés ; **W** pointe les lyres vers un clic. Les snapshots gardent son état dans le plan. Rien ne part sur le réseau.

## Patch et numérotation

- L'onglet **Patch** liste tous les projecteurs par univers et adresse, avec leur calque et leur groupe. Un clic sur une ligne sélectionne le projecteur (Maj ou Ctrl pour plusieurs).
- **Number all…** (inspecteur, sans sélection) numérote les projecteurs ; avec une sélection, seulement ceux-là. Des projecteurs cliqués un par un sont numérotés dans l'ordre des clics.
- Le patch donne les adresses à la suite, dans l'ordre des Fixture ID, chaque projecteur prenant le nombre de canaux de son mode.
- La liste de patch s'exporte en CSV (Export).

## Moteurs et charges

- **H** (ou l'onglet Hoist) accroche un moteur à chaîne là où tu cliques sur un truss. L'inspecteur règle sa charge maximale d'utilisation, sa place le long du truss, son propre poids et celui de sa chaîne (au mètre ou au total).
- Chaque moteur pend d'un **point d'accroche**, 10 m au-dessus sauf réglage contraire (X, Y, hauteur, ou **Hang plumb**). Le point d'accroche reste en place quand le truss bouge : la chaîne penche alors.
- Chaque structure sur moteurs est calculée comme un ensemble : ce que porte chaque moteur (en rouge au-delà de sa limite), la flexion, l'effort tranchant et la flèche comparés aux tables du fabricant, et ce que prend chaque point d'accroche, vers le bas et de côté.
- Une structure pend là où les tractions latérales des chaînes s'équilibrent. Dessinée ailleurs (les chaînes penchant toutes du même côté), elle se balancerait : **Laisser pendre**, dans l'inspecteur de ses perches ou de ses moteurs, la garde à sa position d'équilibre, les points d'accroche restant en place.
- On peut donner le poids d'une perche simple (au mètre ou au total : 2 kg pour 2,5 m font 0,8 kg/m).
- **Trusses as they hang on their chains** (menu Plot) les dessine tels que calculés, leur flexion agrandie.
- C'est une aide à vérifier par un rigger : les charges sont statiques, sans coefficient dynamique.

## Aperçu et PDF

- **Preview** montre les feuilles telles qu'elles s'impriment, en A3 ou A4. **In the PDF** coche les pages : le plan, à plat, la face, le côté, le rapport des projecteurs, les poids par position et le calcul de charges. **Pages** les montre toutes en petit : glisse une page pour la déplacer, clique pour l'ouvrir, **Échap** revient aux Pages.
- **Pages 3D** : dans la vue 3D, **Add to the PDF** prend la vue telle qu'elle est comme une page ; **Sketch** (K) la dessine en croquis.
- Sur une page de dessin, **Fixture IDs**, **Patch** et **Stage directions** affichent ou masquent ces étiquettes pour cette vue. Les étiquettes se glissent sur la feuille là où elles se lisent le mieux ; un clic droit règle leur taille.
- **Zoom to an area** imprime une partie d'une vue à plus grande échelle ; **Free scale** remplit le dessin, à l'échelle usuelle la plus proche au-dessus (1:47 s'imprime à 1:50).
- **Le cartouche** porte le titre, le lieu, la date, l'échelle et la légende. Tire son bord latéral pour l'élargir (la légende passe sur plus de colonnes), son bord bas pour l'agrandir en hauteur, son coin pour tout agrandir ; un double-clic sur un bord lui rend sa taille habituelle. **Title block on the plan** le pose sur le dessin, là où tu le glisses.
- **La légende** : un clic droit sur une entrée, **Modifier son texte…**, change le nom, le mode, les canaux et le faisceau de son type, et ajoute une ligne libre, pour un type qui en remplace un introuvable sur GDTF Share. Le rapport des projecteurs les reprend aussi.
- **Contacts** : sans sélection, coche **Contacts dans le cartouche** dans l'inspecteur et ajoutes-en autant qu'il faut, chacun avec fonction, entreprise, nom, téléphone et mail, et un logo affiché à côté. **Date dans le cartouche**, juste au-dessus, affiche ou retire la date.
- **Export** fait le PDF complet, ou deux : **éclairage seul**, et **structure, charges et poids**.

## Fichiers et échanges

- Les plans s'enregistrent en fichiers `.lxplot`. **Recent** liste les dix derniers.
- Le travail non enregistré est gardé : si LXPlot s'arrête sans enregistrer, le lancement suivant le propose (**Recover**, **Throw Away** ou **Later**).
- Les scènes **MVR** s'ouvrent comme des plans et s'exportent pour les consoles et les visualiseurs : projecteurs avec patch, ID et positions, truss, calques et groupes (groupes de groupes compris).
- Depuis un terminal : `lxplot convert plan.lxplot plan.pdf` (avec `--lighting` ou `--structure` pour une seule partie), `lxplot update-library`, `lxplot --version`.

## Raccourcis

**?** montre tous les raccourcis. Les plus utilisés :

| Touches | Effet |
|---|---|
| Espace | Accrocher le type choisi sous le pointeur |
| P · S · M · H | Perche ou truss · formes · mètre · moteur |
| Ctrl+G · Ctrl+Maj+G | Grouper · retirer un niveau |
| Alt+G · Alt+Maj+G | Entrer dans un groupe, suivant · remonter |
| Alt+clic | Un élément hors de son groupe ; sur l'œil d'un calque, ce calque seul |
| R | Tourner dans la vue sous le pointeur |
| X · Y · Z | Aligner |
| Maj+D | Répartir entre deux clics |
| T | Même type |
| 4 · F | Quatre vues · cadrer |
| O · W | Simuler · pointer d'un clic |
| Tab | Onglet suivant |
| Shift+Tab | Vue de plot suivante (dessus, face, dos, côtés, toutes) |
| Échap | Retour à la sélection ; dans une page, retour aux Pages |
| F1 | Ce guide |
