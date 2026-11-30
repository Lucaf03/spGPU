# STRUTTURA DELLA DOCUMENTAZIONE
1. Abstract
2. Introduzione: introduzione al progetto generale, ai linguaggi e tool utilizzati.
3. ISA: quali istruzioni sono contenute in spISA, il loro formato 
4. Single core microarchitecture: architettura generale del singlecore (non serve spiegare cosa contiene spPIPE o spEXEC), presenza della clipping unit, controllo degli acceleratori hardware, FPS counter
5. Acceleratori hardware: overview matematica degli algoritmi utilizzati e integrazione nel core.
6. Framebuffer e tiles: come è organizzata la memoria, la differenza tra il framebuffer completo e le tiles, il double buffering, lettura ed aggiornamento della coordinata Z, flusso bloccante del segnale di swap.
7. Multi core microarchitecture: architettura generale del multicore, multiplexer in uscita, clipping
8. Scheduler: come funziona lo scheduler, la differenza tra istruzioni broadcast e no, come è gestita la backpressure delle FIFO piene e la bounding box.
9. Interfaccia verso la CPU: AXI Stream, come funziona brevemente e come è implementato.
10. Software: overview dell'architettura software con le API della gpu.
11. Test effettuati e risultati ottenuti: risultati della sintesi e implementazione su FPGA di utilizzo risorse e potenza se disponibile, confronto tra single e multi core, prestazioni in termini di FPS sui test effettuati (lasciare tabella vuota in questo caso poi sarò io a riempirla con gli FPS letti).
12. Appendice: tutorial preciso su come fare il setup su Vivado dell'intero progetto ossia quali blocchi ip mettere e quali impostazioni dei blocchi scegliere.

# STILE
Lo stile deve essere tecnico ma non ti devi perdere in dettagli inutili. Scrivi in un inglese preciso, semplice e tecnico.

# Fonti
Attieniti ai file RTL del progetto, ai test effettuati in /home/luca/spGPU_tests, ai risultati ottenuti in BENCHMARK.md, al progetto Vivado in /home/luca/spGPU E ai file Vitis in /home/luca/Documenti/vitis_workspace e ovviamente allo storico della chat.
