# Simulate a hand edit to the source parameter without updating the prepared records.
file(READ "${INPUT}" catalog)
string(REGEX MATCH "\"ant[.]nElements\"[^\n]*" setting "${catalog}")
string(REPLACE "{24}" "{16}" edited "${setting}")
if(edited STREQUAL setting)
    message(FATAL_ERROR "Cannot find the 24-element source setting in ${INPUT}")
endif()
string(REPLACE "${setting}" "${edited}" catalog "${catalog}")
file(WRITE "${OUTPUT}" "${catalog}")
