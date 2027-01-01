file(READ "${INPUT}" n)
string(STRIP "${n}" n)
file(WRITE "${OUT}" "#define FACTOR ${n}\n")
