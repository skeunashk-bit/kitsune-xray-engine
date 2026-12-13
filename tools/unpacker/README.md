# kxr_unpack — распаковщик архивов X-Ray (.db / .xdb)

Использует из движка `xrCore/LzHuf.cpp`, `xrCore/trivial_encryptor.cpp` и `3rd_party/Src/lzo/lzo1x_d2.c`.
Сборка (MSVC): `cl /O2 /MT /EHsc /std:c++17 /utf-8 /I<stub> /I3rd_party/Src/lzo tools/unpacker/main.cpp ...`
