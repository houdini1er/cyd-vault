idf_component_register(SRCS "main.cpp" INCLUDE_DIRS ".")
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-error)
# Ecran : decommentez au besoin
# target_compile_definitions(${COMPONENT_LIB} PRIVATE CYD_ILI9341)   # variante ILI9341
# target_compile_definitions(${COMPONENT_LIB} PRIVATE CYD_INVERT=1)  # couleurs en negatif
# target_compile_definitions(${COMPONENT_LIB} PRIVATE CYD_RGB=1)     # rouge et bleu inverses
