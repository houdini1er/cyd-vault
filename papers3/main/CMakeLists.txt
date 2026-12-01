# Le composant principal depend de tous les composants (M5Unified, libsodium, littlefs)
idf_component_register(SRCS "main.cpp"
                       INCLUDE_DIRS "." "../../main"
                       EMBED_TXTFILES "wordlist_eff.txt")
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-error)
