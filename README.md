# gitgraph

Visualizzatore della storia di un repository Git,
ispirato al Revision Graph di TortoiseSVN. C11 + SDL3/SDL3_ttf, Windows.

**[Scarica gitgraph.exe per Windows x64](bin/gitgraph.exe?raw=true)**.
Basta l'eseguibile portatile e Git nel PATH. Non servono DLL aggiuntive.

L'apertura e la consultazione sono in sola lettura. **Update** richiede
esplicitamente a Git di contattare il remoto e aggiornare il branch corrente
e i file di lavoro. **Go here** cambia il commit della copia di lavoro dopo
conferma. **Repository > Local tags** permette di creare ed eliminare tag
locali. I comandi usano processi `git` esterni, senza shell.

## Stato

- **Fase 1 (completata)**: lettura della storia, modello dei branch
  (padre/punto di diramazione/stato/motivazione), test automatici.
- **Fase 2 (completata)**: parser di `graph.cfg` con wildcard e validazione.
- **Fase 3 (completata)**: disposizione del grafo (layout headless): nodi per
  branch, corsie, righe e archi padre/suggerito; nessuna finestra.
- **Fase 4 (completata)**: layout dei commit (riga, corsia, proprietario,
  archi tra commit), etichette dei riferimenti remoti sulla corsia del locale,
  catene anonime con corsie riusabili; `gitgraph_dump --layout`.
- **Fase 5 (completata)**: disegno con SDL3/SDL3_ttf (`gitgraph`): geometria
  della scena senza SDL (`src/render.c`), finestra con riquadri dei commit e
  archi a gomito sulla riga, blocchi-commit verdi dei branch in una riga propria
  sotto il primo commit ed etichette gialle dei tag, marcatura di HEAD, diramazioni
  ambigue tratteggiate, scorrimento e zoom; disegno verificabile senza finestra
  (driver `dummy`).
- **Fase 6 (completata)**: archi di merge piu' sottili e trasparenti delle
  catene, con il commit di destinazione evidenziato; selezione di commit e rami
  con pannello dei dettagli, barra di stato e copia dell'hash; filtri "soli
  locali" e "antenati di un ramo" con righe e corsie compatte; strumenti
  `gitgraph_dump --summary` e `--suggest-parents`; opzioni GUI `--select` e
  `--filter` per gli screenshot headless.
- **Fase 7 (completata)**: toolbar in alto con ricerca (branch, tag, hash o
  prefisso, testo in messaggio/autore con navigazione F3/Shift+F3 e lista
  compatta dei risultati cliccabile nel pannello), zoom, ricarica, pannello e
  filtro locale; opzione `--search` per i test headless.

## Struttura

    src/util.h/.c      helper (allocazione, stringhe, esecuzione processi)
    src/gitdata.h/.c   lettura, monitoraggio locale, fetch e fast-forward
    src/repo_tools.*   modifiche locali, storia di un file e tag
    src/gui_tools.*    dialoghi del menu Repository
    src/config.h/.c    configurazione: parser di graph.cfg (wildcard, validazione)
    src/history.h/.c   modello dei branch dedotto dalla storia
    src/layout.h/.c    disposizione del grafo (corsie, righe, archi; commit)
    src/render.h/.c    geometria della scena da disegnare (senza SDL)
    src/dump_main.c    strumento di ispezione testuale (gitgraph_dump)
    src/gui_main.c     finestra SDL3/SDL3_ttf (gitgraph)
    tests/             generatori del repo di prova e test automatici
    CMakeLists.txt     build con CMake

`util`, `config`, `gitdata`, `history`, `layout`, `render` non dipendono da SDL.

## Requisiti

**Piattaforma: solo Windows.** `src/gitdata.c` usa le API Win32
(`CreateProcessW`, pipe, thread) e gli script di test invocano `cmd.exe`:
non c'è un porting per Linux/macOS e il tentativo di compilare altrove viene
fermato subito da CMake con un messaggio esplicito.

- Windows con Git nel PATH.
- Un compilatore C11 e CMake >= 3.20.
- La GUI portatile richiede anche G++ e scarica le dipendenze alla prima
  configurazione. Per la GUI dinamica installare SDL3 e SDL3_ttf.

### MSYS2 UCRT64 (sviluppo con DLL)

    pacman -S mingw-w64-ucrt-x86_64-gcc \
              mingw-w64-ucrt-x86_64-cmake \
              mingw-w64-ucrt-x86_64-ninja \
              mingw-w64-ucrt-x86_64-sdl3 \
              mingw-w64-ucrt-x86_64-sdl3-ttf

### MSVC (alternativa documentata)

Con [vcpkg](https://vcpkg.io) per le dipendenze future:

    vcpkg install sdl3 sdl3-ttf
    cmake -S . -B build -DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake
    cmake --build build --config Release

## Compilazione dinamica facoltativa

Da MSYS2 UCRT64 (o da un prompt con gcc/cmake/ninja nel PATH):

    cmake -S . -B build -G Ninja -DGG_PORTABLE=OFF
    cmake --build build

Eseguibili prodotti: `build/gitgraph_dump` (ispezione testuale) e
`build/gitgraph` (la GUI SDL3/SDL3_ttf). La GUI e' facoltativa: se SDL3 e
SDL3_ttf non si trovano, `gitgraph` non viene creato e i test restano quelli
headless. Si puo' disattivare con `-DGG_BUILD_GUI=OFF`. Dopo la build le DLL
importate (SDL3, SDL3_ttf e le loro dipendenze) vengono copiate accanto
all'eseguibile, cosi' funziona anche senza la directory dei binari di SDL nel
PATH. Su Windows l'eseguibile usa il sottosistema grafico: all'avvio non apre
una finestra console. In headless gli argomenti Unicode arrivano in UTF-8 e
stdout/stderr restano redirigibili.

## Versione portatile (predefinita con MinGW-w64 x64)

Per Windows x64, da un terminale con MSYS2 MINGW64, GCC/G++, CMake, Ninja
e Git nel PATH. Alla prima configurazione servono Internet e spazio per
compilare i sorgenti delle librerie. Le versioni e gli SHA-256 sono in
`cmake/portable.cmake`. Usare una directory distinta dalla build con DLL.

    cmake -S . -B build-portable -G Ninja -DGG_PORTABLE=ON -DCMAKE_BUILD_TYPE=Release
    cmake --build build-portable --parallel 4
    ctest --test-dir build-portable --output-on-failure
    cmake --install build-portable --component Portable --prefix bin

Per i colleghi basta copiare **`bin/gitgraph.exe`**.
Servono Windows 10/11 x64 e Git nel PATH. I font sono quelli di Windows.
L'eseguibile non e' firmato: SmartScreen potrebbe chiedere conferma.
Se si copia il file in un repository, Git potrebbe mostrarlo tra i file
non tracciati. Per evitarlo si puo' usare `.git/info/exclude` oppure tenere
l'eseguibile sul desktop e trascinarci sopra la cartella.

### Distribuzione e licenze

Conservare gli avvisi incorporati nell'eseguibile. Per leggerli da cmd:

    gitgraph.exe --licenses

Per sfogliarli una pagina alla volta o salvarli in UTF-8:

    gitgraph.exe --licenses | more
    gitgraph.exe --licenses > licenze.txt

GitGraph e' MIT. La versione portatile usa SDL3 e SDL3_ttf (zlib),
FreeType (scelta FTL), HarfBuzz (Old MIT) e i runtime MinGW/GCC
(inclusa la GCC Runtime Library Exception). Non include Git o i font.
Portions of this software are copyright (c) 2025 The FreeType Project
(https://freetype.org). All rights reserved.

SDL usa la conversione interna dei caratteri. HarfBuzz conserva il supporto
FreeType senza GLib, Graphite2 o ICU. FreeType usa zlib interna, senza
libpng, Brotli o bzip2: i font WOFF2 e le bitmap PNG incorporate nei font
non sono supportati da questa build. Le licenze in `cmake/notices.cmake`
si riferiscono a queste versioni e opzioni: ricontrollarle se cambiano
librerie, configurazione o toolchain.

## Configurazione: graph.cfg

Il file è **facoltativo** e si legge da `<radice-repository>/graph.cfg`.
Se manca la sezione `[long-lived]`, GitGraph cerca nell'ordine `main`,
`master` e `trunk` (anche per i repository importati con git-svn).
Commenti su righe dedicate (`#` o `;`), sezioni nell'ordine che si preferisce,
`chiave = valore` con spazi attorno all'`=` ammessi (e preferiti in `[parents]`
quando il nome contiene `=`):

```ini
# trunk e linee principali, nell'ordine di gerarchia
[long-lived]
main
# con piu' righe che corrispondono allo stesso branch vale la prima
release/hotfix-*
# '*' = qualsiasi sequenza di caratteri, '/' compreso
release/*

[parents]
# dichiarazioni esplicite, senza wildcard
feature/x = main
bugfix/1 = release/1.0
```

- **Commenti**: solo su righe dedicate, con `#` o `;` a inizio riga. Dentro
  una riga di dati `#` e `;` fanno parte del valore, perché i nomi di
  riferimento Git possono contenerli: `feat#1 = main` vale come override di
  `feat#1`. Di conseguenza `main # nota` **non** vale come `main`: viene
  segnalato come nome non valido, senza troncare il valore.
- **`[long-lived]`**: righe di nomi o di pattern, nell'ordine di gerarchia
  usato dal modello e dal layout. L'unico carattere speciale è `*`, che sta
  per "qualsiasi sequenza di caratteri": nei nomi dei branch la barra non è
  un separatore di significato, quindi `release/*` arriva anche a
  `release/2026/q1`. Non ci sono altre espressioni (niente `?`, niente
  espressioni regolari).
  - i nomi raccolti da una riga sono ordinati **naturalmente**: le sequenze
    di cifre si confrontano come numeri, così `release/1.0`, `release/2.0`,
    `release/10.0` (non `1.0`, `10.0`, `2.0`);
  - se un branch corrisponde a più righe **vale la prima**: con
    `release/hotfix-*` prima di `release/*`, `release/hotfix-3` resta dove
    l'ha messo la prima riga e le successive non lo spostano né lo duplicano;
  - un riferimento remoto conta per il suo **nome canonico**:
    per `origin/release/2.0` è `release/2.0`. Se il locale omonimo punta
    allo stesso commit, il remoto è uno **specchio** (relazione certa).
    Con punte diverse, GitGraph unisce la genealogia di due omonimi se Git
    conferma il tracking e le punte sono sulla stessa catena dei primi
    genitori. In assenza di tracking, un solo remoto omonimo sulla stessa
    linea viene associato come ipotesi (`dedotto`), salvo che la sua punta
    coincida già con un altro locale.
  - `git switch -c feature origin/develop` può impostare `origin/develop`
    come upstream di `feature`. GitGraph conserva questa informazione per
    Update. Dopo il primo commit su `feature`, il grafo mostra la
    diramazione dalla base remota `origin/develop`.
- **`[parents]`**: override manuali con precedenza sull'euristica; stato
  `configurato`, non un fatto ricavato da Git. Niente wildcard. Un nome
  esatto ha precedenza. Se esiste solo un remoto `origin/feat`, si può
  scrivere `feat` su entrambi i lati. Se il nome breve è ambiguo, specifica
  il remoto: GitGraph segnala l'avviso nella barra di stato. Se un nome
  contiene `=` (valido in Git), il separatore è un `=` circondato da spazi:
  `feature=experimental = main`. Senza spazi attorno all'`=` vale il primo `=`,
  per compatibilità con il formato storico `branch=parent`.

**Validazione**: un errore rifiuta il file per intero (niente
configurazione a metà) e lo strumento ripiega sul tronco implicito; un
avviso lascia applicare il file. Anche un file **presente ma non
leggibile** (permessi, una directory al suo posto, errore di lettura) viene
rifiutato con un messaggio che lo dice: un file assente, invece, non è un
errore e non produce diagnostica. Sono errori: sezione sconosciuta, riga fuori
da una sezione, intestazione malformata, `=` dentro `[long-lived]`, riga senza
`=` o con un nome mancante in `[parents]`, wildcard in `[parents]`, nome non
valido come riferimento Git, padre uguale al branch, doppio override per lo
stesso branch. Sono avvisi: nome che non esiste nel repository, pattern senza
corrispondenze, voce già long-lived, nome remoto ambiguo, ciclo di override.
Se si forma un ciclo, GitGraph elimina prima un suggerimento, poi una
deduzione. Fra override in conflitto, segnala il ciclo e rende ambiguo
il primo branch in ordine alfabetico.

La barra di stato mostra un messaggio di `graph.cfg`, dando precedenza
agli errori. `gitgraph_dump` stampa in testa l'ordine long-lived e gli
override letti, e la diagnostica completa su stderr.

## Uso

    build/gitgraph_dump.exe [--full] [--layout] [--summary] \
                            [--suggest-parents] [percorso-repo]

Stampa commit (ordine topologico), riferimenti, modello dei branch con
padre, stato e motivazione, e la disposizione del grafo (corsie, righe e
archi). `--full` mostra i messaggi di commit completi. `--layout` stampa solo
la tabella dei commit (riga, corsia, proprietario) e gli archi tra commit.
`--summary` stampa **una riga** di totali: commit, branch locali e remoti, tag,
corsie e rami per stato del padre (certi, dedotti, ambigui, configurati, senza
padre). `--suggest-parents` stampa, per ogni branch ambiguo con un padre
suggerito, un commento con la motivazione e la riga `ramo = padre` gia' pronta
per la sezione `[parents]` di `graph.cfg` (non scrive nessun file).

La GUI si avvia con `build/gitgraph.exe [percorso-repo]` (opzioni e comandi
nella sezione "Rendering").

## Modello dei branch (sintesi)

- **Punto di diramazione**: il primo commit, risalendo la catena dei primi
  genitori dalla punta del branch, in cui un'altra famiglia e' un plausibile
  padre. I candidati sono le famiglie che contengono quel commit, che non stanno
  dentro il branch (discendenti o continuazioni) e che non sono figli suoi (nate
  dalla sua catena). Non e' la raggiungibilita' generica: dopo un merge i
  commit del branch sono raggiungibili da altri, ma la catena dei primi
  genitori non li attraversa, quindi il fork resta quello vero. Il calcolo non
  dipende dall'ordine dei nomi: un branch che incontra la **punta** di un
  altro ramo si e' diramato li'; i tronchi (long-lived) proseguono sempre, per
  che non possono essere una diramazione di un altro ramo.
- **Proprietario dei commit**: ogni commit del log ha al massimo un
  proprietario (`History.commit_owner`). I tronchi reclamano la
  loro catena dei primi genitori per primi, nell'ordine di `[long-lived]`.
  Un remoto omonimo in anticipo lungo la stessa catena ha precedenza sui
  rami laterali per il tratto che prolunga il tronco. Poi
  ogni altro ramo reclama, risalendo dalla punta, i commit non ancora
  assegnati, fermandosi al primo gia' assegnato (il suo punto di diramazione).
  Nella visita dei rami restanti il padre precede i figli, cosi' il figlio si ferma al fork e
  non risale oltre. Restano senza proprietario i **tratti condivisi** fra
  rami ambigui e le **catene anonime**, ad esempio quelle di un ramo
  cancellato dopo un merge. Hanno corsie distinte.
- **Biforcazioni**: né l'ordine alfabetico né la data del primo commit
  distinguono il padre dal figlio. Il test `invariance` permuta i
  nomi e verifica che stato, padre, candidati e padre suggerito restino
  identici in ogni permutazione.
- **Ogni riferimento conserva la sua punta**: due riferimenti con lo stesso
  nome canonico ma punte diverse (`main` e `origin/main` indietro di un
  commit) restano due riferimenti distinti, ciascuno con la propria punta; lo
  **specchio** si dichiara solo quando la punta coincide davvero. Per una
  coppia locale/upstream omonima e allineata GitGraph usa la punta più avanzata per
  ricostruire la linea, mantenendo entrambi i riferimenti per la navigazione.
  Un puntatore già sul tronco viene mostrato come etichetta nella sua corsia.
- **Primo commit proprio** (`first_own_commit`): il piu' vecchio commit
  proprio del branch, cioe' il figlio del punto di diramazione; serve a
  ordinare i fratelli nel layout. Assente per i branch assorbiti o
  fast-forward.
- **Genealogia non determinabile**: quando nessun branch puo' essere il padre
  (nessun ramo piu' antico condiviso, o nessun candidato sopravvive ai
  filtri), il modello lo dichiara: stato `nessuno`, messaggio che lo dice e
  `genealogy_undetermined` a `true` nel modello.
- **Stati del padre**: `certo` (specchio o tracking indicato da Git fra
  rami omonimi e allineati), `configurato` (dichiarato in
  `[parents]` di `graph.cfg`, non un fatto dedotto), `dedotto` (una sola
  ipotesi plausibile), `ambiguo` (piu' ipotesi indistinguibili: non si inventa
  un padre), `nessuno`. Si sceglie in quest'ordine: se il punto di diramazione
  e' la punta di un'altra famiglia, quella famiglia e' il padre (lo decide la
  struttura); se un candidato ha integrato il branch con un merge (la punta del
  branch sta nella sua storia), e' il padre (lo dice la struttura; vale anche se
  e' nato dallo stesso punto, perche' il merge e' un fatto), ma **solo se la
  prova identifica un unico candidato**: con piu' candidati che hanno integrato
  il branch la struttura non distingue e non si sceglie il primo trovato
  (l'ordine dei riferimenti non e' un fatto di Git), quindi si prosegue con le
  regole seguenti; se fra i candidati
  c'e' un tronco, e' il padre (un long-lived non si deduce, e' dichiarato); se
  resta un solo candidato, e' il padre dedotto. Il tronco e il candidato unico
  decidono pero' solo quando sul punto non ci sono fratelli. Due rami nati
  dallo **stesso punto di diramazione** (nessuno
  contenente l'altro) sono sempre `ambigui` l'uno con l'altro, anche se il
  candidato e' uno solo: senza ordine di nascita la struttura non distingue
  chi e' nato prima, e l'unico modo per dirlo e' dichiararlo in `[parents]`.
  Il test `invariance` copre anche il caso di due candidati che hanno integrato
  lo stesso branch con un merge: resta `ambiguo` e la motivazione lo dichiara.
- **Padre suggerito**: nei bivi ambigui entrambi i rami suggeriscono il
  tronco comune. Se manca un tronco restano senza suggerimento. Il tratto
  condiviso ha una corsia propria, con i commit in lilla. I blocchi dei due
  rami sono sotto i rispettivi primi commit esclusivi. Se `[parents]`
  risolve il bivio, il tratto comune passa nella corsia del padre indicato.
  Git non registra l'ordine di creazione dei rami.
- **Configurare il tronco comune**: con `branch1 = main`, `branch2 = main`
  o entrambe le righe proposte da `--suggest-parents`, B1 e B2 restano
  condivisi. Le righe confermano il padre dei rami, ma lasciano aperta
  l'attribuzione dei due commit. `branch2 = branch1` assegna invece B1 e
  B2 a `branch1`; la relazione inversa li assegna a `branch2`.
- **Gli ambigui si risolvono con `[parents]`**: finche' il padre non e'
  dichiarato in `graph.cfg`, il caso resta ambiguo e il layout mostra il
  suggerimento come tratteggio. Un override valido ha precedenza assoluta e
  rende il padre `configurato`. Esempio: nel repository di prova `branch2` e'
  nato da un commit (B2) che sta sia sulla catena di `branch1` sia su quella di
  `sp`, quindi il suggerimento è `main`; la riga `branch2 = branch1` nella
  sezione `[parents]` lo rende configurato. Due fratelli nati dallo stesso
  punto (`feature/login` e `bugfix/crash` nel repository di riproduzione mk3)
  si dichiarano allo stesso modo.
- **Gruppi di alias**: piu' riferimenti sulla stessa punta formano una
  famiglia (stessa catena, quindi stesso padre dedotto); fra piu' branch
  **locali** sulla stessa punta resta ambiguo quale sia il nome del padre, e
  la motivazione lo dichiara.
- **Long-lived**: sono il tronco o le linee principali; non hanno padre
  dedotto, ne' punto di diramazione, ne' candidati.
- **Branch cancellati**: per un merge con due genitori e messaggio
  `Merge branch 'nome'`, i dettagli dei commit anonimi sul ramo integrato
  riportano il nome come indizio storico. Il testo non crea un branch
  selezionabile e non modifica i genitori reali.
- Dettagli e dimostrazione dei filtri: `src/history.h` e l'intestazione di
  `src/history.c`.

### Complessita'

Con `C` commit, `R` riferimenti, `G <= R` famiglie di branch e `L_g` la
lunghezza della catena dei primi genitori della famiglia `g`:

- indici dei genitori e mappa hash -> indice: `O(C + genitori)`, una volta;
- quante famiglie hanno ogni commit sulla catena (`nchain`) e punto di
  diramazione di ogni famiglia: `O(S L_g)` (una sola passata sulle catene);
- matrici per commit: il tronco che possiede il commit, la famiglia che
  contiene la punta di un'altra, i pari sui punti di diramazione: `O(S L_g)`,
  con memoria legata al numero di riferimenti (le liste dei pari coprono solo
  i punti di diramazione e le punte, non tutti i commit condivisi);
- bitset di raggiungibilita': `O(S |raggiungibili|)`;
- deduzione dei padri: una sola passata `O(G^2 + S L_g)`;
- controllo delle relazioni circolari: `O(R)` sui grafi aciclici (mappa
  nome->nodo e memoizzazione dei nodi gia' verificati).

Nessun cammino viene ripercorso per ogni coppia di branch: il costo cresce
linearmente con la dimensione del repository, non con il prodotto
`riferimenti x lunghezza delle catene`. Misure su questa macchina (Release,
gcc 16.2 MSYS2 UCRT64, `gitgraph_dump` su repository sintetici identici a
quelli dei test di scala): 22 riferimenti/392 commit 0,29 s, 84/1561 0,28 s,
266/4035 0,31 s, 363/10.000 1,0 s, 1130/50.000 4,6 s (di cui 2,9 s di
costruzione del modello: le regole nuove percorrono le catene piu' volte del
vecchio contatore di proprietari, e le liste dei pari sostituiscono la matrice
di relazioni `G x G`). I budget dei test sono 3 s, 30 s e 15 s.

## Disposizione del grafo (layout)

`gitgraph_dump` stampa anche la disposizione: un nodo per branch, con la corsia
(colonna) e la riga (posizione topologica della punta, 0 = commit piu'
recente), piu' gli archi. `--layout` mostra invece la disposizione a livello di
commit: una riga per commit, con la corsia del proprietario e il proprietario,
e gli archi tra commit.

- **Nodi**: un nodo per riferimento, alla riga della sua punta. I riferimenti
  con la stessa punta (alias) condividono riga e corsia: sono lo stesso ramo e
  non finiscono in corsie diverse.
- **Corsie**: i tronchi (long-lived) prendono le prime corsie, nell'ordine di
  `[long-lived]`: il tronco e' la corsia 0. Subito dopo i tronchi viene il
  **blocco anonimo** (vedi sotto), seguito dai tratti condivisi e dai rami
  con nome. Questi riutilizzano
  la prima corsia libera in ordine di riga. L'intervallo occupato comprende
  le punte, i commit propri e i tratti verticali fino ai gomiti di diramazione
  e di merge, estremi inclusi. Due intervalli disgiunti possono condividere
  la corsia senza unire i rami. Le colonne risultanti sono ordinate secondo
  la prima famiglia incontrata nella visita genealogica (fratelli dal piu'
  vecchio al piu' recente).
- **Etichette**: `main` e `origin/main` allineati sulla catena dei primi
  genitori condividono la corsia, anche quando una punta è più avanti.
  Se le storie divergono rimangono separate. I riferimenti già sul tronco si leggono
  all'altezza del commit a cui puntano.
- **Archi fra branch**: continui verso il padre certo, configurato o dedotto;
  tratteggiati verso il padre **suggerito** di un caso ambiguo, da mostrare
  tratteggiato finche' `[parents]` non dichiara il padre vero. Le etichette
  remote e i riferimenti della stessa famiglia non producono un arco: sono lo
  stesso ramo.
- **Commit**: ogni commit ha una riga (la sua posizione topologica, la stessa
  del dump) e una corsia: quella del proprietario, condivisa o anonima. Gli archi tra commit
  hanno un tipo esplicito, uno solo per genitore: **primo genitore** (il
  genitore nella stessa corsia, la catena), **genitore di merge** (secondo
  genitore e successivi) e **diramazione** (il primo genitore in un'altra
  corsia). L'arco di diramazione parte dal primo commit esclusivo di un ramo
  (o dal fondo di un tratto anonimo o condiviso) e va al suo primo genitore reale,
  non al punto di fork del modello: cosi' non duplica mai un arco di catena.
- **Catene anonime**: i commit senza ramo e fuori dai tratti condivisi formano
  catene, componenti connesse unite dai primi genitori. Il blocco delle corsie
  anonime sta subito a destra dei tronchi e prima dei rami con nome (i commit
  orfani restano accanto al tronco da cui pendono); nessun nodo-branch usa una
  corsia del blocco. Le catene con intervalli disgiunti possono condividere
  una corsia. Il calcolo include i tratti verticali fino alla base della catena
  e agli eventuali merge. La stessa regola vale fra tratti condivisi.
  Così nessun arco passa sopra il nodo di un'altra catena nella stessa
  corsia, ed e' il caso normale che N rami creati, mergiati e cancellati in
  sequenza usino **una sola** corsia anonima. La larghezza del blocco e'
  `anon_lane_count` (le corsie vanno da `anon_lane` a `anon_lane +
  anon_lane_count - 1`).
- **Nessun nome nelle scelte**: corsie, righe e proprietari non cambiano se si
  rinominano i riferimenti. Il test `invariance` confronta la disposizione
  (branch e commit) in ogni permutazione, insieme al resto del modello.
- **Solo numeri, nessuna finestra**: la fase 3 calcola le posizioni. La
  geometria del disegno (fase 5) e' in `src/render.c`, sempre senza SDL; il
  disegno vero e proprio e' in `src/gui_main.c`.

## Rendering

`gitgraph` disegna la scena in una finestra SDL3/SDL3_ttf. La geometria e' il
modulo `render` (senza SDL): dai numeri del layout produce, in **unita' di
scena** (x = corsia, y = riga, 0 = commit piu' recente in alto), i punti dei
commit, le polilinee degli archi, i blocchi-commit dei branch e le ancore
delle etichette dei tag. A zoom 1 le card sono larghe 134 px; commit e branch
sono alti 48 px, i tag 24 px. Il disegnatore sceglie
passo di corsia e di riga, margini, zoom e scorrimento, e traduce in pixel.

Cosa si vede:

- **Commit**: un riquadro grigio con l'hash abbreviato per ogni commit, su
  sfondo chiaro e con corsie distanziate. HEAD ha un bordo corallo spesso, la
  destinazione di un merge in blu; i commit anonimi (senza proprietario) hanno
  un riquadro grigio attenuato.
- **Archi**: ogni riga ha un solo commit, quindi il gomito sta **su una riga**
  e non su una mezzeria. Il primo genitore e' un segmento verticale; la
  **diramazione** e' verticale nella corsia del figlio fino alla riga del
  genitore, poi orizzontale fino alla corsia del genitore; il **genitore di
  merge** e' orizzontale alla riga del commit di merge fino alla corsia del
  genitore, poi verticale in quella corsia fino al genitore. Se la verticale
  attraverserebbe un altro commit visibile, passa nello spazio fra le corsie
  e rientra all'altezza del commit integrato. Per esempio, se `feature`
  integra M1 e `main` avanza a M2, la linea aggira M2 e arriva a M1.
- **Archi di merge**: il genitore di merge (e i successivi) si disegna piu'
  sottile e con una tinta blu; il riquadro del commit al quale arriva
  l'arco riprende la stessa tinta, anche quando il ramo prosegue oltre.
- **Diramazioni ambigue**: non si disegnano archi a livello di branch. Quando il
  padre e' ambiguo (padre suggerito, vedi il modello), l'arco di diramazione
  dal commit proprietario piu' vecchio al primo genitore si disegna
  **tratteggiato**. Il tratteggio resta anche all'ingresso di un tratto
  condiviso quando `[parents]` indica solo il tronco comune.
- **Branch e tag**: riquadri collegati al commit. Il nome di ogni branch e'
  in un riquadro-commit **verde** centrato sulla corsia, in una **riga propria
  subito sotto il primo commit del ramo** (il piu' vecchio commit posseduto dal
  branch, in basso nel grafo), collegato a quel commit da un tratto verticale:
  e' il "commit zero" del branch, nello stile di TortoiseSVN. La riga del
  blocco allunga il grafo e fa slittare di una riga i commit successivi; il
  blocco si disegna per ultimo, sopra a commit, archi e tag, quindi non viene
  mai coperto; resta visibile e cliccabile anche senza font o sotto lo zoom
  minimo del testo (in tal caso senza testo). Il blocco compare solo se la
  punta del branch e' visibile: un filtro che nasconde la punta fa sparire
  anche il blocco. Un riferimento senza
  commit propri (per esempio un remoto specchio) usa il primo commit di un
  branch con la stessa punta; altrimenti resta sulla propria punta. I branch
  dello stesso commit condividono un solo riquadro, col rappresentante per
  primo; HEAD si distingue con il testo in grassetto. I tag sono etichette
  gialle in alto a destra del commit puntato. I nomi lunghi vengono abbreviati
  nel grafo; restano completi
  nei dettagli. La ricerca dalla toolbar o con `--search` accetta al massimo
  127 byte di testo.
- **Selezione**: il click sinistro su un commit lo seleziona (bordo blu) ed
  evidenzia gli archi verso i suoi genitori e figli; il click su un blocco di
  branch seleziona il ramo, evidenzia i suoi commit, il tratto condiviso
  adiacente lungo i primi genitori e l'arco di diramazione e
  attenua il resto; il click su un'etichetta di tag seleziona il commit
  puntato. Il click nel vuoto deseleziona. Il trascinamento non seleziona.
- **Pannello dei dettagli** (~380 px): si accende di default quando c'e' una
  selezione e si attiva con Tab. Mostra hash completo, autore, data, messaggio
  (a capo, max 12 righe), genitori abbreviati (\"merge\" se sono piu' d'uno),
  riferimenti, ramo proprietario con padre, stato, motivazione e padre
  suggerito. `C` copia il nome completo del branch selezionato oppure,
  per un commit, l'hash completo. Esc prima deseleziona, poi esce.
  La barra di stato riporta commit visibili, corsie, filtro attivo e selezione.
- **Filtri**: R nasconde i remoti (restano i soli commit raggiungibili da
  branch locali, tag o HEAD; i blocchi dei branch remoti spariscono). Con un
  branch
  selezionato, B mostra solo la storia ancestrale della sua punta (premuto di
  nuovo torna alla vista intera). A azzera selezione e filtri.
  Il filtro e' solo una maschera di commit visibili: righe e corsie
  si compattano senza buchi (le righe proprie dei blocchi branch restano
  inserite sotto i commit visibili) e gli archi con un estremo nascosto vengono
  scartati, ma Layout e History non cambiano.

Comandi: frecce per scorrere, PagSu/PagGiu di una schermata, Home/Fine,
`+`/`-` per lo zoom, `0` per tornare all'inizio, ESC per deselezionare (poi
uscire); rotella del mouse per scorrere, Ctrl+rotella per lo zoom,
trascinamento col tasto sinistro per spostare la vista. Click sinistro per
selezionare, Tab per il pannello, C per copiare nome o hash, R/B/A per i filtri.
Il disegno e' cullato sulle righe visibili, cosi' un repository grande resta
scorrevole.

Passando il mouse sui pulsanti della toolbar appare una breve descrizione.
**Details** apre e chiude il pannello, **Local** alterna la vista locale e
quella completa, **Default** cancella ricerca, selezione e filtri. `1:1`
riporta lo zoom al 100%.

**Current Pos** centra il commit corrente (`HEAD`) nell'area del grafo,
conservando zoom e selezione. Se il filtro nasconde HEAD viene disattivato.
La minimappa in alto a destra mostra l'intero grafo filtrato: il rettangolo
blu indica la parte in vista, il rosso indica HEAD. Trascina il rettangolo
blu con il tasto sinistro per spostare la vista o clicca altrove nella mappa
per raggiungere quella zona. La minimappa resta visibile sotto il puntatore;
si nasconde solo nelle viste molto piccole o senza commit.

**Copy** nel menu del clic destro copia l'hash completo del commit indicato
o della punta del branch, senza cambiare selezione. Nei blocchi con piu'
branch vale il primo nome visualizzato. Il tasto `C` su un branch continua
a copiarne il nome.

**Go here** nel menu del clic destro aggiorna la copia di lavoro dopo
conferma e centra HEAD. Richiede Git 2.23 o successivo.

- **Commit**: esegue `git switch --detach` con l'hash completo. Se sei gia'
  sul commit, centra la vista senza scollegare il branch.
- **Branch locale**: esegue `git switch` sul branch. Per uscire da
  **DETACHED HEAD** fai clic destro sul riquadro del branch e scegli
  **Go here**, anche quando la punta coincide con il commit corrente.
- **Branch remoto**: passa al locale omonimo, senza pull. Se manca, crea
  un branch locale con tracking del remoto. Ad esempio, da `origin/feature`
  crea `feature` con upstream `origin/feature`: con la configurazione Git
  standard, dopo un commit basta `git push`. Se il branch locale esiste
  gia', il suo upstream resta invariato. Nei riquadri con piu' nomi
  il sottomenu permette di scegliere il branch.

Prima del cambio esegui commit o stash delle modifiche ai file tracciati.
GitGraph non forza il cambio, protegge i file ignorati da sovrascritture
e non aggiorna ricorsivamente i submodule. La barra di stato segnala
**DETACHED HEAD**. Per conservare eventuali nuovi commit fatti in questa
modalita', crea un branch con `git switch -c nome` prima di spostarti.

**Settings** nella toolbar apre le preferenze della GUI:

- **Reuse columns** (predefinito) riutilizza le colonne dei rami disgiunti.
  **Use a separate column** assegna una colonna a ciascuna famiglia di
  branch. In entrambi i casi il tronco resta a sinistra, anche se il
  remoto in anticipo ha un padre suggerito. Con **OK** il grafo si aggiorna
  subito, mantenendo filtro, zoom e selezione.
- **WinMerge executable**: inserisci il percorso completo di `WinMergeU.exe`
  oppure sceglilo con **Browse...**. Il percorso ha precedenza sulla scelta
  dello strumento in Git. Svuota il campo per tornare alla scelta automatica.

Le preferenze sono comuni ai repository e vengono salvate in
`%LOCALAPPDATA%\GitGraph\settings.ini` (UTF-8). Se manca l'INI, la GUI usa
i valori predefiniti e crea il file alla prima conferma con **OK**. Esempio:

```ini
[Graph]
CompactBranches=true

[Tools]
WinMerge=C:\Program Files\WinMerge\WinMergeU.exe
```

I comandi headless usano il layout
compatto indipendentemente dalle preferenze della GUI.

**Confronto tra commit**: clicca sul primo commit, poi fai `Ctrl+clic`
sul secondo. Un quadratino blu identifica ciascuna delle due selezioni.
Fai clic destro su uno dei due e scegli **Check for modifications...**.
Il primo commit appare a sinistra e il secondo a destra. Un altro
`Ctrl+clic` su un terzo commit sostituisce il secondo; un clic semplice
torna alla selezione singola.

GitGraph esegue `git difftool --dir-diff` con i due hash completi e mostra
in un unico confronto i file diversi. A percorso vuoto usa `diff.guitool`, poi `diff.tool`
e, se entrambi mancano, WinMerge. Serve un programma installato che sappia
confrontare directory e resti in esecuzione fino alla chiusura del confronto:
Git elimina allora le cartelle temporanee. Per scegliere esplicitamente
WinMerge puoi usare `git config --global diff.guitool winmerge`.
Se i contenuti coincidono, appare un messaggio nella barra di stato.

**Repository** (`Ctrl+G`) apre i comandi sul repository corrente:

- **Advanced search** combina autore, messaggio e intervallo di date.
  Le date sono quelle del committer in UTC, estremi inclusi, nel formato
  `YYYY-MM-DD`. Tutti i campi compilati devono corrispondere. Puoi usare gli
  stessi filtri nella toolbar e con `--search`, ad esempio:

      author:"Mario Rossi" message:fix since:2026-01-01 until:2026-03-31
      date:2026-01-10 message:"correzione layout"

  Il confronto ignora maiuscole e minuscole ASCII. La ricerca semplice
  continua a riconoscere anche hash, branch e tag. `F3` e `Shift+F3`
  scorrono i risultati visibili nel grafo.
- **Uncommitted changes** mostra lo stato dell'indice e della copia di lavoro
  nelle due colonne iniziali. Seleziona un file per vedere separatamente le
  modifiche staged e quelle ancora da aggiungere. L'anteprima viene troncata
  a 512 KiB. I file non tracciati sono elencati con `??`, senza anteprima;
  quelli ignorati sono esclusi. Le rinomine appaiono come rimozione e aggiunta.
  **Reload** rilegge lo stato. Un doppio clic apre la cronologia del file.
- **File history** accetta un file selezionato con **Browse** o un percorso
  relativo alla radice, anche per un file cancellato. Usa `git log --follow`
  a partire da HEAD. I commit visibili compaiono nel pannello dei risultati:
  selezionali con un clic o naviga con `F3` e `Shift+F3`.
- **Local tags** elenca i tag e permette di raggiungere il commit associato.
  Il nuovo tag punta al commit selezionato o, in assenza di selezione, a
  HEAD. Controlla l'hash indicato in **Target**. Lascia vuota l'annotazione
  per un tag leggero. La creazione non sovrascrive tag esistenti; la rimozione
  richiede conferma e verifica che il tag non sia cambiato. Nessun push.
- **Reload local graph** rilegge il repository senza contattare il remoto.

**Aggiornamento automatico**: GitGraph controlla le notifiche locali di Windows
circa una volta al secondo e rilegge il grafo quando cambiano HEAD, branch,
tag o `graph.cfg`. Controlla anche la directory condivisa dei worktree.
Un controllo periodico locale dei riferimenti recupera eventuali notifiche
perse. Le modifiche sul server diventano visibili dopo un fetch, anche
eseguito da un altro programma. Non vengono pianificati fetch automatici.

**Refresh** (`F5`) esegue `git fetch` in background e rilegge il grafo.
Aggiorna i riferimenti remoti senza eseguire il pull o modificare i file
di lavoro. Refresh e Update rispettano le impostazioni di Git per il pruning.
Per rimuovere durante il fetch i riferimenti ai branch cancellati sul server,
puoi impostare `git config --local fetch.prune true` nel repository.
Verifica prima i refspec personalizzati: se includono i tag, anche i tag
locali possono essere rimossi. Il titolo mostra il
percorso corrente. Ctrl+rotella mantiene il punto sotto il mouse nei limiti
del grafo. Passando sui nodi si leggono i nomi di branch e tag o l'autore,
la data UTC e un'anteprima del messaggio. `C` conferma la copia nella barra
di stato per due secondi.

`Ctrl+F` attiva la ricerca e seleziona il testo. `Ctrl+A` seleziona tutto,
`Ctrl+V` incolla la prima riga. Frecce sinistra/destra, Home e Fine spostano
il cursore; Backspace e Canc eliminano il carattere precedente o successivo
oppure la selezione. Invio cerca, Esc torna al grafo.

**Update** esegue un solo `git fetch` e, se riesce, `git merge --ff-only
--no-autostash --no-overwrite-ignore @{upstream}` in background, poi rilegge
il grafo anche in caso di errore. Richiede un branch con upstream configurato.
Git rifiuta l'avanzamento se le storie divergono o se sovrascriverebbe
file ignorati. La barra di
stato mostra l'esito. Durante l'operazione le richieste di Refresh e Update
sono ignorate. La chiusura interrompe un fetch in corso e lascia terminare
un cambio branch o un fast-forward gia' avviato.

Il repository non deve contenere ne' l'eseguibile ne' le DLL.
Avviando `gitgraph.exe` senza argomenti la GUI cerca `.git` nella cartella
dell'eseguibile e poi nelle cartelle superiori. Apre il repository piu'
vicino, anche nei worktree. Se non lo trova si apre la schermata iniziale con
`Seleziona cartella` e con la possibilita' di trascinare una cartella sulla
finestra. Con un argomento si apre direttamente il repository:

    build/gitgraph "D:\Repositories\ProgettoA"

Il percorso puo' essere anche una sottocartella o un file: si risale alla
prima cartella che contiene `.git` (`.git` puo' essere una directory o un
file, come nei worktree). Come `git` senza `GIT_CEILING_DIRECTORIES`, se una
cartella scelta non e' un repository viene usato il primo antenato con
`.git`; se non ce n'e' alcuno, resta il percorso scelto e `gitdata_load()`
segnala l'errore. Se il carico fallisce, la schermata
iniziale mostra l'errore e permette di riprovare (in modalita' headless,
invece, l'errore termina il programma). Durante il disegno, un altro
repository trascinato sulla finestra sostituisce quello aperto; `F5`
aggiorna sempre quello corrente. Se vengono trascinati piu' file insieme,
nella schermata iniziale vale il primo percorso valido, durante il disegno
l'ultimo. Le opzioni `--select` e `--filter` si
applicano al repository scelto: se non sono valide, in modalita' interattiva
compare un avviso nella barra di stato, mentre in modalita' headless il
programma termina con errore.

### DPI e monitor multipli

Su Windows la finestra dichiara Per-Monitor V2. La GUI usa la scala del
monitor corrente per toolbar, pannelli e grafo; lo zoom del grafo resta
indipendente. Le dimensioni indicate sopra sono riferite al 100%. Al cambio
di scala il testo viene rasterizzato di nuovo e i click vengono convertiti
nelle coordinate logiche del renderer. `--width` e `--height` restano le
dimensioni iniziali della finestra in pixel su Windows.

Per diagnosticare un passaggio tra monitor impostare `GITGRAPH_DEBUG_DPI=1`:
il log mostra display, scala, output e area logica quando cambiano.
In headless la scala predefinita e' 1; `GITGRAPH_HEADLESS_SCALE` permette di
simulare valori da 1 a 4 (es. `1.25` o `1.5`) lasciando invariata la
risoluzione del BMP. La simulazione non modifica le impostazioni di Windows.

### Verifica senza finestra

La finestra e' facoltativa per la verifica: con `--headless` (o con
`--screenshot`) il programma usa il driver video `dummy` e il renderer
software, cosi' disegna senza aprire nulla:

    build/gitgraph [--font PERCORSO] [--width N] [--height N] \
                   [--headless] [--screenshot FILE.bmp] [--frames N] \
                   [--select HASH|BRANCH] [--filter local|ancestors:BRANCH] \
                   [percorso-repo]

`--screenshot` disegna un fotogramma, salva un BMP ed esce; `--frames N`
disegna N fotogrammi ed esce. Il font predefinito e' un font di sistema
(`--font` per sceglierne un altro); senza font le etichette non vengono
disegnate ma il grafo si'. `--select` seleziona all'avvio un branch (per nome)
oppure un commit (hash completo o prefisso non ambiguo) e accende il pannello;
con `--filter` il commit selezionato deve restare visibile nella scena,
altrimenti il programma esce con errore (per esempio `--filter local --select
origin/feature` se `origin/feature` non è raggiungibile da un riferimento
locale). `--filter` parte con la vista filtrata: `local` (senza remoti) oppure
`ancestors:NOME` (storia ancestrale del branch). Servono soprattutto per gli
screenshot headless, ma funzionano anche con la finestra.

## Test

    ctest --test-dir build --output-on-failure

Diciannove test senza finestra (15 se la GUI non e' compilata):

1. `make_test_repo` genera il repository di prova e un secondo repository con
   un branch e un tag dal nome oltre 512 byte (la fixture rimuove prima i soli
   percorsi attesi `<build>/test-repos/gitgraph_test_repo` e
   `<build>/test-repos/longrefs`, scritti nel codice della fixture);
2. `core` verifica parsing, topologia, modello dei branch, alias, motivazioni
   (in particolare il padre suggerito e la motivazione che lo dichiara),
   override, long-lived, determinismo, quoting degli argomenti,
   scelta delle voci del PATH per `git.exe` (vuota, `.`, `..`, relativa, con
   virgolette, UNC, assoluta: provata sulla funzione, non sulla ricerca, che
   vale una volta sola per processo; per ogni voce è verificata anche la
   costruzione del candidato `...\git.exe`: virgolette e spazi ai bordi
   tolti, barre finali in stile Unix riscritte come barra Windows, radice
   del drive senza barra replicata, `.` e le voci relative senza candidato),
   cattura di stdout/stderr senza blocco (pipe riempite oltre la capacità,
   entrambe le pipe attive contemporaneamente, uscita non zero e fallimento
   della creazione dei thread di lettura), conversione dei percorsi UTF-16 in
   UTF-8 (un percorso non ASCII che in UTF-8 supera `MAX_PATH` byte non viene
   troncato: la lunghezza necessaria e' dichiarata e il buffer e' dimensionato
   sul caso peggiore) e sicurezza della ricerca di git:
   un `git.exe` finto nella directory corrente non deve mai essere eseguito al
   posto del vero; verifica inoltre che `err` sia davvero opzionale (chiamate con `NULL` e con `err_size == 0`, nei percorsi di successo e di errore) e che un branch e un tag con nome oltre 512 byte arrivino integri da `GitData` a `History` e `Layout`;
3. `config` verifica `graph.cfg`: sezioni, commenti su righe dedicate, `#` e
   `;` dentro i nomi, BOM/CRLF, wildcard con ordine naturale, barra
   attraversata, priorita' della prima riga che corrisponde, riferimenti remoti
   per nome canonico, tronco implicito, validazione dei nomi di riferimento
   (comprese le lunghezze attorno al suffisso `.lock`), file assente/illeggibile
   (directory al suo posto)/vuoto, casi di errore che rifiutano il file, avvisi
   che lo lasciano valido, cicli di override (nessuno, due nodi, catena lunga,
   cicli distinti, ciascuno segnalato una volta) e uso end-to-end dentro il
   repository di prova (override → stato `configurato`, long-lived senza fork
   né candidati, remoto con punta diversa che mantiene la genealogia dedotta) e
   motivazioni che non cominciano mai con un separatore "; " senza testo prima;
4. `layout` verifica la disposizione del grafo (fase 3/4): un nodo per branch
   alla riga della sua punta, il tronco in corsia 0, i long-lived nelle prime
   corsie secondo `[long-lived]`, gli alias sulla stessa punta nella stessa
   corsia, le **etichette remote** (`origin/main`, `upstream/main` sulla
   corsia di `main`; `origin/branch1` etichetta di `branch1`), archi continui
   verso il padre e tratteggiati verso il suggerito (`branch1` -> `main`,
   `branch2` -> `main`), corsie contigue 0..lanes-1 col **blocco anonimo**
   subito dopo i tronchi. Verifica inoltre la **disposizione dei commit**: una
   cella per commit con riga, corsia e proprietario attesi (`A`,`B`,`C` a
   `main`; `B1`,`B2` condivisi; `B3` a `branch1`; `C1`,`C2` a `branch2`; il merge a `main`), la
   catena dei primi genitori del tronco sulla sua corsia, l'arco di merge verso
   il secondo genitore, l'arco di diramazione dal commit proprietario piu'
   vecchio al suo primo genitore reale (in un'altra corsia), il commit `T1`
   (branch cancellato) nella corsia anonima e il determinismo (nodi, archi,
   commit). Su un repository sintetico costruito dal test (main `A`,`B`,`C`;
   `branch1` `B1`,`B2`,`B3` da `B`; `branch2` `C1`,`C2` da `B2`; merge
   `--no-ff`; `origin/main` in anticipo e `upstream/main` in ritardo) confronta
   due **tabelle scritte a mano**, dei commit e degli archi tra commit. Su un
   repository con due rami cancellati che si sovrappongono (`x`, `y`) piu' un
   terzo (`z`) creato dopo i merge verifica che le catene stiano in due corsie
   anonime (X e Y distinte, Z riusa), e su uno con 30 rami creati, mergiati e
   cancellati in sequenza che basti **una sola** corsia anonima. Su una storia
   raggiungibile **solo tramite tag** (nessun branch locale o remoto) verifica
   che le celle dei commit e gli archi si costruiscano comunque, con tutti i
   commit anonimi in una corsia, e che un modello senza rami e senza commit
   resti vuoto (e `layout_free` lo rilasci). Infine un
   modello artificiale con un ciclo di paternita' verifica che le famiglie che
   la visita in profondita' non raggiunge ricevano comunque una corsia. Le
   stesse regole (compresa la proprieta' che nessun arco passi sopra il nodo di
   un'altra catena nella stessa corsia) sono ripetute su ogni modello dalla
   proprieta' condivisa `gg_check_layout`;
5. `render` verifica la geometria della scena (fasi 5 e 6): un punto per commit
   alla sua corsia e riga (con indice del commit, HEAD marcato, anonimi
   marcati), un arco per ogni arco tra commit con gli estremi sulle celle, il
   primo genitore verticale di 2 punti, diramazione di 3 e merge fino a 4 punti con il
   gomito **sulla riga** giusta (verificati anche su un layout costruito a
   mano, con coordinate attese), le diramazioni ambigue tratteggiate (e solo
   quelle, col conteggio atteso), i **blocchi branch** (un blocco per commit di
   partenza, branch uniti, centrati sulla corsia in una riga propria sotto il
   commit che allunga il grafo, col rappresentante che preferisce HEAD,
   hit-test ed extent) e le **etichette
   tag** (un gruppo per commit puntato, senza sovrapporsi, hit-test ed extent;
   tutte le card hanno le stesse misure fisse),
   il colore di corsia deterministico dell'API `render` (palette ciclica di
   16; la GUI a riquadri non lo usa), il determinismo (due costruzioni
   identiche) e un layout vuoto che produce una scena vuota. Verifica inoltre
   che la **destinazione di un merge** sia marcata e che la punta di un ramo
   che prosegue dopo il merge non lo sia; la **ricerca sotto il puntatore** (il
   centro di un punto, di un blocco branch e di un'etichetta tag si ritrovano,
   fuori no); il **testo del pannello** (hash
   completo, autore, data, messaggio a capo con al massimo 12 righe, genitori
   abbreviati con "(merge)", riferimenti, ramo proprietario con padre, stato,
   motivazione, padre suggerito); i **filtri** (maschera di commit visibili,
   righe e corsie compatte senza buchi, archi, blocchi ed etichette dei commit
   nascosti assenti, un commit raggiungibile solo da un remoto che sparisce con
   la sua corsia, invarianza di Layout e History). Sul repository di prova e su
   tre
   repository sintetici costruiti dal test (`x`/`y`/`z` cancellati, 30 rami
   mergiati e cancellati in sequenza, un repository pseudo-casuale con seme
   fisso e rami che si sovrappongono) verifica che **nessun punto stia dentro
   un tratto orizzontale** e che **nessun punto di un'altra catena stia dentro
   un tratto verticale**;
6. `dump_smoke` esegue lo strumento di dump;
7. `dump_invalid_date` verifica che un timestamp non rappresentabile venga
   mostrato come `-` invece di produrre una data da dati non inizializzati;
8. `invariance` verifica che la genealogia non dipenda dall'ordine alfabetico:
   per ogni gruppo di branch con nidificazione o fratelli (nel repository di
   prova `branch1`/`branch2`, `branch1`/`sp`, `oA`/`oB`/`oC`,
   `amb1`/`amb2`/`ambbase`, `feature-x`/`rb`/`rm`) costruisce tutte le
   permutazioni dei nomi (fino a 6 per gruppo) e confronta stato, padre,
   candidati, padre suggerito e disposizione (corsie, righe, archi, **celle
   dei commit e archi tra commit**) **per punta di commit**; costruisce inoltre
   due repository piccoli nella directory temporanea (nidificazione e tre rami
   dallo stesso commit, anche con tutti i commit alla stessa ora, come nei
   repository generati in blocco) e li rimuove alla fine. L'unica cosa che non
   viene confrontata e' lo spareggio dichiarato sul nome fra alias:
   li' si verifica la base dello spareggio, non la scelta. Per il caso di **due
   candidati che hanno integrato lo stesso branch con un merge** costruisce un
   repository dedicato e confronta, oltre a tutte le permutazioni dei nomi,
   anche tre ordini diversi dell'array dei riferimenti (identita', invertito,
   ruotato): lo stato deve restare `ambiguo` senza padre, con entrambi i
   candidati e la motivazione che dichiara il merge. Il test verifica anche che
   il grafo dei padri suggeriti non contenga cicli in nessuna permutazione, e
   costruisce i quattro casi di riproduzione mk3 (due rami nati dallo stesso
   punto, modalita' A e B con i nomi in entrambi gli ordini): tutti devono
   risultare `ambigui` con lo stesso tronco suggerito. Il test esamina anche
   le corsie e i blocchi effettivi della scena con e senza riuso.
   `graph_regressions` riproduce `s1` (rami con tratto comune) e `s7`
   (creazione da un upstream di nome diverso dopo un clone) e verifica
   l'output di `--suggest-parents`, gli override con nomi
   remoti, il tracking, i tag annidati e il tronco implicito `trunk`;
9. `make_scale_small` + `scale_small`: ~363 riferimenti / 10.000 commit entro
   3 s; il test verifica il riuso delle corsie (tre in totale nelle fixture
   di scala) e l'assenza di corsie anonime;
10. `make_scale_large` + `scale_large`: ~1130 riferimenti / 50.000 commit entro
   30 s (determinismo verificato anche sul repository grande); misura il
   **filtro locale** su 50.000 commit e verifica che resti sotto 100 ms;
11. `make_scale_deep` + `scale_deep`: ~890 riferimenti / 20.000 commit entro
   15 s, con ogni branch nato dal precedente (catena profonda): verifica il
   controllo delle relazioni circolari e l'ordinamento dei padri;
12. `encoding` verifica che i file in `src/` e `tests/` siano **ASCII**: fallisce
    se un file contiene un byte oltre `0x7F` (quindi anche i byte `C3 82` /
    `C3 83` del mojibake). Script CMake puro, senza compilare;
13. `gui_headless` (solo se la GUI e' compilata) disegna due fotogrammi in
    modalita' headless (driver video `dummy`, renderer software), salva un BMP
    (`<build>/gui_headless.bmp`) ed esce: verifica che la scena si costruisca e
    si disegni senza finestra (la riga `render: ...` stampata dall'eseguibile
    e' il criterio di passaggio);
14. `gui_open` (solo se la GUI e' compilata) testa senza finestra il callback
    del selettore (terzo argomento `-1`, annullamento ed errore) e la
    normalizzazione dei percorsi: repository normale, sottocartella, file
    interno, `.git` come file (worktree), spazi, Unicode, virgolette esterne,
    radice del volume, UNC normale/estesa e contatore di riferimenti del
    selettore;
15. `gui_headless_default_cwd` (solo se la GUI e' compilata) verifica che in
    modalita' headless senza argomenti la directory corrente resti il
    repository di prova, come prima dell'aggiunta della schermata iniziale;
16. `gui_headless_bad_repo` (solo se la GUI e' compilata) verifica che un
    percorso inesistente passato a CLI faccia uscire con errore invece di
    aprire la schermata iniziale.

I repository di scala sono sintetici e deterministici: `tests/make_scale_repo.c`
genera su stdout uno stream per `git fast-import` (commit su `main`, un
`feature/<i>` ogni N commit, un `sub/<i>` mergiato nel proprio feature e un
merge `--no-ff` in `main` ogni due feature), `tests/make_scale_repo.cmake` lo
importa con `git fast-import`. Il budget misura solo lettura del repository e
costruzione del modello, non la generazione.

Il repository di prova contiene: merge `--no-ff`, fast-forward, branch
cancellato, gruppo di alias (piu' branch sullo stesso commit), gruppo isolato
(tre rami dallo stesso commit: tutti ambigui fra loro, senza un tronco
da suggerire), ramo nato da
un commit interno di un altro ramo (che resta ambiguo fra i due rami che lo
contengono),
riferimenti remoti con punte diverse (`origin/main`, `upstream/main`) piu' uno
specchio provato e un alias con nome diverso, ramo nato dal **secondo
genitore** di un merge, merge ripetuti dello stesso branch, storia **ribasata**
(con il commit originale conservato in un altro branch), ramo **senza antenati**
condivisi (genealogia non determinabile), branch con slash, tag annotati e
leggeri multipli, uno stash (da escludere) e un messaggio UTF-8 multi-riga.

Lo script `make_test_repo.bat` crea il repository e **non cancella mai nulla**:
se la directory di destinazione non esiste o e' vuota la usa, altrimenti esce
con errore. La pulizia prima di ogni esecuzione la fa CMake
(`tests/make_test_repo_fixture.cmake`), che rimuove con `file(REMOVE_RECURSE ...)`
il solo percorso atteso `<build>/test-repos/gitgraph_test_repo`, scritto nel
codice della fixture e ricavato dalla directory di build. Anche i repository di
scala stanno sotto `<build>/test-repos/` e la loro pulizia (repository e file
`.stream`) tocca solo il percorso atteso, col nome scritto in `CMakeLists.txt`.

I percorsi possono contenere spazi e caratteri che `cmd.exe` tratta in modo
speciale (`&` e' un separatore di comandi): i percorsi arrivano tramite variabili
d'ambiente, che `cmd.exe` non viene reinterpretato, e quelli passati in linea di
comando sono quotati sul posto. Una build situata, per esempio, in
`C:\dev\repo & build` continua a funzionare.
