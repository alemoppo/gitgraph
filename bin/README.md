# GitGraph portatile per Windows x64

Copia solo [gitgraph.exe](gitgraph.exe?raw=true). Servono Windows 10/11 a
64 bit e Git nel PATH. Le librerie sono incorporate e i font sono quelli
di Windows. L'eseguibile non e' firmato: SmartScreen puo' chiedere conferma.

Con un doppio clic si apre il repository che contiene l'eseguibile oppure
il selettore di cartelle. Puoi anche specificare un percorso:

    gitgraph.exe "C:\progetti\repo"

Il menu **Repository** (`Ctrl+G`) offre ricerca avanzata, modifiche locali,
cronologia di un file e gestione dei tag locali. Il grafo segue i cambiamenti
del repository senza fetch automatici. `F5` esegue il fetch dal remoto.

Per leggere le licenze incorporate:

    gitgraph.exe --licenses

Portions of this software are copyright (c) 2025 The FreeType Project
(https://freetype.org). All rights reserved.

[Istruzioni di compilazione e utilizzo](../README.md)
