// Liste EFF de 7776 mots (un par ligne), integree au programme.
// WORDLIST_PATH : chemin absolu de papers3/main/wordlist_eff.txt, donne par build.sh
#ifndef WORDLIST_PATH
#error "WORDLIST_PATH non defini"
#endif

asm(".section .rodata\n"
    ".global cydv_words_start\n"
    "cydv_words_start:\n"
    ".incbin \"" WORDLIST_PATH "\"\n"
    ".global cydv_words_end\n"
    "cydv_words_end:\n"
    ".byte 0\n"
    ".previous\n");
