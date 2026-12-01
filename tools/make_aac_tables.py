"""Generates src/media/aac_tables.c and aac_tables.h: the constant tables of the AAC-LC decoder.

The Huffman code books and the scalefactor band tables are data from ISO/IEC 13818-7 (Annex A,
Tables 45 to 57, Table 33), typed in here as (length:codeword) pairs in index order. Every code
book is canonical, so it is stored as the symbols sorted by code plus the number of codes of each
length. Everything else is computed from the formulas in the standard.

    python tools/make_aac_tables.py
"""
import math
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUTPUT_C = ROOT / "src" / "media" / "aac_tables.c"
OUTPUT_H = ROOT / "src" / "media" / "aac_tables.h"

MAX_CODE_LENGTH = 19

CODEBOOKS = [
    """
    18:3ffe8 18:3ffe6 18:3ffe7 18:3ffe5 19:7fff5 19:7fff1 19:7ffed 19:7fff6 19:7ffee 19:7ffef
    19:7fff0 19:7fffc 19:7fffd 19:7ffff 19:7fffe 19:7fff7 19:7fff8 19:7fffb 19:7fff9 18:3ffe4
    19:7fffa 18:3ffe3 17:1ffef 17:1fff0 16:fff5 17:1ffee 16:fff2 16:fff3 16:fff4 16:fff1 15:7ff6
    15:7ff7 14:3ff9 14:3ff5 14:3ff7 14:3ff3 14:3ff6 14:3ff2 13:1ff7 13:1ff5 12:ff9 12:ff7 12:ff6
    11:7f9 12:ff4 11:7f8 10:3f9 10:3f7 10:3f5 9:1f8 9:1f7 8:fa 8:f8 8:f6 7:79 6:3a 6:38 5:1a 4:b
    3:4 1:0 4:a 4:c 5:1b 6:39 6:3b 7:78 7:7a 8:f7 8:f9 9:1f6 9:1f9 10:3f4 10:3f6 10:3f8 11:7f5
    11:7f4 11:7f6 11:7f7 12:ff5 12:ff8 13:1ff4 13:1ff6 13:1ff8 14:3ff8 14:3ff4 16:fff0 15:7ff4
    16:fff6 15:7ff5 18:3ffe2 19:7ffd9 19:7ffda 19:7ffdb 19:7ffdc 19:7ffdd 19:7ffde 19:7ffd8
    19:7ffd2 19:7ffd3 19:7ffd4 19:7ffd5 19:7ffd6 19:7fff2 19:7ffdf 19:7ffe7 19:7ffe8 19:7ffe9
    19:7ffea 19:7ffeb 19:7ffe6 19:7ffe0 19:7ffe1 19:7ffe2 19:7ffe3 19:7ffe4 19:7ffe5 19:7ffd7
    19:7ffec 19:7fff4 19:7fff3
    """,
    """
    11:7f8 9:1f1 11:7fd 10:3f5 7:68 10:3f0 11:7f7 9:1ec 11:7f5 10:3f1 7:72 10:3f4 7:74 5:11 7:76
    9:1eb 7:6c 10:3f6 11:7fc 9:1e1 11:7f1 9:1f0 7:61 9:1f6 11:7f2 9:1ea 11:7fb 9:1f2 7:69 9:1ed
    7:77 5:17 7:6f 9:1e6 7:64 9:1e5 7:67 5:15 7:62 5:12 1:0 5:14 7:65 5:16 7:6d 9:1e9 7:63 9:1e4
    7:6b 5:13 7:71 9:1e3 7:70 9:1f3 11:7fe 9:1e7 11:7f3 9:1ef 7:60 9:1ee 11:7f0 9:1e2 11:7fa 10:3f3
    7:6a 9:1e8 7:75 5:10 7:73 9:1f4 7:6e 10:3f7 11:7f6 9:1e0 11:7f9 10:3f2 7:66 9:1f5 11:7ff 9:1f7
    11:7f4
    """,
    """
    9:1f3 7:6f 9:1fd 8:eb 6:23 8:ea 9:1f7 8:e8 9:1fa 8:f2 6:2d 7:70 6:20 5:6 6:2b 7:6e 6:28 8:e9
    9:1f9 7:66 8:f8 8:e7 6:1b 8:f1 9:1f4 7:6b 9:1f5 8:ec 6:2a 7:6c 6:2c 5:a 6:27 7:67 6:1a 8:f5
    6:24 5:8 6:1f 5:9 3:0 5:7 6:1d 5:b 6:30 8:ef 6:1c 7:64 6:1e 5:c 6:29 8:f3 6:2f 8:f0 9:1fc 7:71
    9:1f2 8:f4 6:21 8:e6 8:f7 7:68 9:1f8 8:ee 6:22 7:65 6:31 4:2 6:26 8:ed 6:25 7:6a 9:1fb 7:72
    9:1fe 7:69 6:2e 8:f6 9:1ff 7:6d 9:1f6
    """,
    """
    1:0 4:9 8:ef 4:b 5:19 8:f0 9:1eb 9:1e6 10:3f2 4:a 6:35 9:1ef 6:34 6:37 9:1e9 9:1ed 9:1e7 10:3f3
    9:1ee 10:3ed 13:1ffa 9:1ec 9:1f2 11:7f9 11:7f8 10:3f8 12:ff8 4:8 6:38 10:3f6 6:36 7:75 10:3f1
    10:3eb 10:3ec 12:ff4 5:18 7:76 11:7f4 6:39 7:74 10:3ef 9:1f3 9:1f4 11:7f6 9:1e8 10:3ea 13:1ffc
    8:f2 9:1f1 12:ffb 10:3f5 11:7f3 12:ffc 8:ee 10:3f7 15:7ffe 9:1f0 11:7f5 15:7ffd 13:1ffb 14:3ffa
    16:ffff 8:f1 10:3f0 14:3ffc 9:1ea 10:3ee 14:3ffb 12:ff6 12:ffa 15:7ffc 11:7f2 12:ff5 16:fffe
    10:3f4 11:7f7 15:7ffb 12:ff7 12:ff9 15:7ffa
    """,
    """
    4:7 5:16 8:f6 5:18 4:8 8:ef 9:1ef 8:f3 11:7f8 5:19 5:17 8:ed 5:15 4:1 8:e2 8:f0 7:70 10:3f0
    9:1ee 8:f1 11:7fa 8:ee 8:e4 10:3f2 11:7f6 10:3ef 11:7fd 4:5 5:14 8:f2 4:9 4:4 8:e5 8:f4 8:e8
    10:3f4 4:6 4:2 8:e7 4:3 4:0 7:6b 8:e3 7:69 9:1f3 8:eb 8:e6 10:3f6 7:6e 7:6a 9:1f4 10:3ec 9:1f0
    10:3f9 8:f5 8:ec 11:7fb 8:ea 7:6f 10:3f7 11:7f9 10:3f3 12:fff 8:e9 7:6d 10:3f8 7:6c 7:68 9:1f5
    10:3ee 9:1f2 11:7f4 11:7f7 10:3f1 12:ffe 10:3ed 9:1f1 11:7f5 11:7fe 10:3f5 11:7fc
    """,
    """
    13:1fff 12:ff7 11:7f4 11:7e8 10:3f1 11:7ee 11:7f9 12:ff8 13:1ffd 12:ffd 11:7f1 10:3e8 9:1e8
    8:f0 9:1ec 10:3ee 11:7f2 12:ffa 12:ff4 10:3ef 9:1f2 8:e8 7:70 8:ec 9:1f0 10:3ea 11:7f3 11:7eb
    9:1eb 8:ea 5:1a 4:8 5:19 8:ee 9:1ef 11:7ed 10:3f0 8:f2 7:73 4:b 1:0 4:a 7:71 8:f3 11:7e9 11:7ef
    9:1ee 8:ef 5:18 4:9 5:1b 8:eb 9:1e9 11:7ec 11:7f6 10:3eb 9:1f3 8:ed 7:72 8:e9 9:1f1 10:3ed
    11:7f7 12:ff6 11:7f0 10:3e9 9:1ed 8:f1 9:1ea 10:3ec 11:7f8 12:ff9 13:1ffc 12:ffc 12:ff5 11:7ea
    10:3f3 10:3f2 11:7f5 12:ffb 13:1ffe
    """,
    """
    11:7fe 10:3fd 9:1f1 9:1eb 9:1f4 9:1ea 9:1f0 10:3fc 11:7fd 10:3f6 9:1e5 8:ea 7:6c 7:71 7:68 8:f0
    9:1e6 10:3f7 9:1f3 8:ef 6:32 6:27 6:28 6:26 6:31 8:eb 9:1f7 9:1e8 7:6f 6:2e 4:8 4:4 4:6 6:29
    7:6b 9:1ee 9:1ef 7:72 6:2d 4:2 4:0 4:3 6:2f 7:73 9:1fa 9:1e7 7:6e 6:2b 4:7 4:1 4:5 6:2c 7:6d
    9:1ec 9:1f9 8:ee 6:30 6:24 6:2a 6:25 6:33 8:ec 9:1f2 10:3f8 9:1e4 8:ed 7:6a 7:70 7:69 7:74 8:f1
    10:3fa 11:7ff 10:3f9 9:1f6 9:1ed 9:1f8 9:1e9 9:1f5 10:3fb 11:7fc
    """,
    """
    1:0 3:5 6:37 7:74 8:f2 9:1eb 10:3ed 11:7f7 3:4 4:c 6:35 7:71 8:ec 8:ee 9:1ee 9:1f5 6:36 6:34
    7:72 8:ea 8:f1 9:1e9 9:1f3 10:3f5 7:73 7:70 8:eb 8:f0 9:1f1 9:1f0 10:3ec 10:3fa 8:f3 8:ed 9:1e8
    9:1ef 10:3ef 10:3f1 10:3f9 11:7fb 9:1ed 8:ef 9:1ea 9:1f2 10:3f3 10:3f8 11:7f9 11:7fc 10:3ee
    9:1ec 9:1f4 10:3f4 10:3f7 11:7f8 12:ffd 12:ffe 11:7f6 10:3f0 10:3f2 10:3f6 11:7fa 11:7fd 12:ffc
    12:fff
    """,
    """
    5:e 4:5 5:10 6:30 7:6f 8:f1 9:1fa 10:3fe 4:3 3:0 4:4 5:12 6:2c 7:6a 7:75 8:f8 5:f 4:2 4:6 5:14
    6:2e 7:69 7:72 8:f5 6:2f 5:11 5:13 6:2a 6:32 7:6c 8:ec 8:fa 7:71 6:2b 6:2d 6:31 7:6d 7:70 8:f2
    9:1f9 8:ef 7:68 6:33 7:6b 7:6e 8:ee 8:f9 10:3fc 9:1f8 7:74 7:73 8:ed 8:f0 8:f6 9:1f6 9:1fd
    10:3fd 8:f3 8:f4 8:f7 9:1f7 9:1fb 9:1fc 10:3ff
    """,
    """
    1:0 3:5 6:37 8:e7 9:1de 10:3ce 10:3d9 11:7c8 11:7cd 12:fc8 12:fdd 13:1fe4 13:1fec 3:4 4:c 6:35
    7:72 8:ea 8:ed 9:1e2 10:3d1 10:3d3 10:3e0 11:7d8 12:fcf 12:fd5 6:36 6:34 7:71 8:e8 8:ec 9:1e1
    10:3cf 10:3dd 10:3db 11:7d0 12:fc7 12:fd4 12:fe4 8:e6 7:70 8:e9 9:1dd 9:1e3 10:3d2 10:3dc
    11:7cc 11:7ca 11:7de 12:fd8 12:fea 13:1fdb 9:1df 8:eb 9:1dc 9:1e6 10:3d5 10:3de 11:7cb 11:7dd
    11:7dc 12:fcd 12:fe2 12:fe7 13:1fe1 10:3d0 9:1e0 9:1e4 10:3d6 11:7c5 11:7d1 11:7db 12:fd2
    11:7e0 12:fd9 12:feb 13:1fe3 13:1fe9 11:7c4 9:1e5 10:3d7 11:7c6 11:7cf 11:7da 12:fcb 12:fda
    12:fe3 12:fe9 13:1fe6 13:1ff3 13:1ff7 11:7d3 10:3d8 10:3e1 11:7d4 11:7d9 12:fd3 12:fde 13:1fdd
    13:1fd9 13:1fe2 13:1fea 13:1ff1 13:1ff6 11:7d2 10:3d4 10:3da 11:7c7 11:7d7 11:7e2 12:fce 12:fdb
    13:1fd8 13:1fee 14:3ff0 13:1ff4 14:3ff2 11:7e1 10:3df 11:7c9 11:7d6 12:fca 12:fd0 12:fe5 12:fe6
    13:1feb 13:1fef 14:3ff3 14:3ff4 14:3ff5 12:fe0 11:7ce 11:7d5 12:fc6 12:fd1 12:fe1 13:1fe0
    13:1fe8 13:1ff0 14:3ff1 14:3ff8 14:3ff6 15:7ffc 12:fe8 11:7df 12:fc9 12:fd7 12:fdc 13:1fdc
    13:1fdf 13:1fed 13:1ff5 14:3ff9 14:3ffb 15:7ffd 15:7ffe 13:1fe7 12:fcc 12:fd6 12:fdf 13:1fde
    13:1fda 13:1fe5 13:1ff2 14:3ffa 14:3ff7 14:3ffc 14:3ffd 15:7fff
    """,
    """
    6:22 5:8 6:1d 6:26 7:5f 8:d3 9:1cf 10:3d0 10:3d7 10:3ed 11:7f0 11:7f6 12:ffd 5:7 4:0 4:1 5:9
    6:20 7:54 7:60 8:d5 8:dc 9:1d4 10:3cd 10:3de 11:7e7 6:1c 4:2 5:6 5:c 6:1e 6:28 7:5b 8:cd 8:d9
    9:1ce 9:1dc 10:3d9 10:3f1 6:25 5:b 5:a 5:d 6:24 7:57 7:61 8:cc 8:dd 9:1cc 9:1de 10:3d3 10:3e7
    7:5d 6:21 6:1f 6:23 6:27 7:59 7:64 8:d8 8:df 9:1d2 9:1e2 10:3dd 10:3ee 8:d1 7:55 6:29 7:56 7:58
    7:62 8:ce 8:e0 8:e2 9:1da 10:3d4 10:3e3 11:7eb 9:1c9 7:5e 7:5a 7:5c 7:63 8:ca 8:da 9:1c7 9:1ca
    9:1e0 10:3db 10:3e8 11:7ec 9:1e3 8:d2 8:cb 8:d0 8:d7 8:db 9:1c6 9:1d5 9:1d8 10:3ca 10:3da
    11:7ea 11:7f1 9:1e1 8:d4 8:cf 8:d6 8:de 8:e1 9:1d0 9:1d6 10:3d1 10:3d5 10:3f2 11:7ee 11:7fb
    10:3e9 9:1cd 9:1c8 9:1cb 9:1d1 9:1d7 9:1df 10:3cf 10:3e0 10:3ef 11:7e6 11:7f8 12:ffa 10:3eb
    9:1dd 9:1d3 9:1d9 9:1db 10:3d2 10:3cc 10:3dc 10:3ea 11:7ed 11:7f3 11:7f9 12:ff9 11:7f2 10:3ce
    9:1e4 10:3cb 10:3d8 10:3d6 10:3e2 10:3e5 11:7e8 11:7f4 11:7f5 11:7f7 12:ffb 11:7fa 10:3ec
    10:3df 10:3e1 10:3e4 10:3e6 10:3f0 11:7e9 11:7ef 12:ff8 12:ffe 12:ffc 12:fff
    """,
    """
    4:0 5:6 6:19 7:3d 8:9c 8:c6 9:1a7 10:390 10:3c2 10:3df 11:7e6 11:7f3 12:ffb 11:7ec 12:ffa
    12:ffe 10:38e 5:5 4:1 5:8 6:14 7:37 7:42 8:92 8:af 9:191 9:1a5 9:1b5 10:39e 10:3c0 10:3a2
    10:3cd 11:7d6 8:ae 6:17 5:7 5:9 6:18 7:39 7:40 8:8e 8:a3 8:b8 9:199 9:1ac 9:1c1 10:3b1 10:396
    10:3be 10:3ca 8:9d 7:3c 6:15 6:16 6:1a 7:3b 7:44 8:91 8:a5 8:be 9:196 9:1ae 9:1b9 10:3a1 10:391
    10:3a5 10:3d5 8:94 8:9a 7:36 7:38 7:3a 7:41 8:8c 8:9b 8:b0 8:c3 9:19e 9:1ab 9:1bc 10:39f 10:38f
    10:3a9 10:3cf 8:93 8:bf 7:3e 7:3f 7:43 7:45 8:9e 8:a7 8:b9 9:194 9:1a2 9:1ba 9:1c3 10:3a6
    10:3a7 10:3bb 10:3d4 8:9f 9:1a0 8:8f 8:8d 8:90 8:98 8:a6 8:b6 8:c4 9:19f 9:1af 9:1bf 10:399
    10:3bf 10:3b4 10:3c9 10:3e7 8:a8 9:1b6 8:ab 8:a4 8:aa 8:b2 8:c2 8:c5 9:198 9:1a4 9:1b8 10:38c
    10:3a4 10:3c4 10:3c6 10:3dd 10:3e8 8:ad 10:3af 9:192 8:bd 8:bc 9:18e 9:197 9:19a 9:1a3 9:1b1
    10:38d 10:398 10:3b7 10:3d3 10:3d1 10:3db 11:7dd 8:b4 10:3de 9:1a9 9:19b 9:19c 9:1a1 9:1aa
    9:1ad 9:1b3 10:38b 10:3b2 10:3b8 10:3ce 10:3e1 10:3e0 11:7d2 11:7e5 8:b7 11:7e3 9:1bb 9:1a8
    9:1a6 9:1b0 9:1b2 9:1b7 10:39b 10:39a 10:3ba 10:3b5 10:3d6 11:7d7 10:3e4 11:7d8 11:7ea 8:ba
    11:7e8 10:3a0 9:1bd 9:1b4 10:38a 9:1c4 10:392 10:3aa 10:3b0 10:3bc 10:3d7 11:7d4 11:7dc 11:7db
    11:7d5 11:7f0 8:c1 11:7fb 10:3c8 10:3a3 10:395 10:39d 10:3ac 10:3ae 10:3c5 10:3d8 10:3e2 10:3e6
    11:7e4 11:7e7 11:7e0 11:7e9 11:7f7 9:190 11:7f2 10:393 9:1be 9:1c0 10:394 10:397 10:3ad 10:3c3
    10:3c1 10:3d2 11:7da 11:7d9 11:7df 11:7eb 11:7f4 11:7fa 9:195 11:7f8 10:3bd 10:39c 10:3ab
    10:3a8 10:3b3 10:3b9 10:3d0 10:3e3 10:3e5 11:7e2 11:7de 11:7ed 11:7f1 11:7f9 11:7fc 9:193
    12:ffd 10:3dc 10:3b6 10:3c7 10:3cc 10:3cb 10:3d9 10:3da 11:7d3 11:7e1 11:7ee 11:7ef 11:7f5
    11:7f6 12:ffc 12:fff 9:19d 9:1c2 8:b5 8:a1 8:96 8:97 8:95 8:99 8:a0 8:a2 8:ac 8:a9 8:b1 8:b3
    8:bb 8:c0 9:18f 5:4
    """,
]

SWB_LONG = [
    [0, 4, 8, 12, 16, 20, 24, 28, 32, 36, 40, 44, 48, 52, 56, 64, 72, 80, 88, 96, 108, 120, 132,
     144, 156, 172, 188, 212, 240, 276, 320, 384, 448, 512, 576, 640, 704, 768, 832, 896, 960,
     1024],
    [0, 4, 8, 12, 16, 20, 24, 28, 32, 36, 40, 44, 48, 52, 56, 64, 72, 80, 88, 100, 112, 124, 140,
     156, 172, 192, 216, 240, 268, 304, 344, 384, 424, 464, 504, 544, 584, 624, 664, 704, 744, 784,
     824, 864, 904, 944, 984, 1024],
    [0, 4, 8, 12, 16, 20, 24, 28, 32, 36, 40, 48, 56, 64, 72, 80, 88, 96, 108, 120, 132, 144, 160,
     176, 196, 216, 240, 264, 292, 320, 352, 384, 416, 448, 480, 512, 544, 576, 608, 640, 672, 704,
     736, 768, 800, 832, 864, 896, 928, 1024],
    [0, 4, 8, 12, 16, 20, 24, 28, 32, 36, 40, 48, 56, 64, 72, 80, 88, 96, 108, 120, 132, 144, 160,
     176, 196, 216, 240, 264, 292, 320, 352, 384, 416, 448, 480, 512, 544, 576, 608, 640, 672, 704,
     736, 768, 800, 832, 864, 896, 928, 960, 992, 1024],
    [0, 4, 8, 12, 16, 20, 24, 28, 32, 36, 40, 44, 52, 60, 68, 76, 84, 92, 100, 108, 116, 124, 136,
     148, 160, 172, 188, 204, 220, 240, 260, 284, 308, 336, 364, 396, 432, 468, 508, 552, 600, 652,
     704, 768, 832, 896, 960, 1024],
    [0, 8, 16, 24, 32, 40, 48, 56, 64, 72, 80, 88, 100, 112, 124, 136, 148, 160, 172, 184, 196,
     212, 228, 244, 260, 280, 300, 320, 344, 368, 396, 424, 456, 492, 532, 572, 616, 664, 716, 772,
     832, 896, 960, 1024],
    [0, 12, 24, 36, 48, 60, 72, 84, 96, 108, 120, 132, 144, 156, 172, 188, 204, 220, 236, 252, 268,
     288, 308, 328, 348, 372, 396, 420, 448, 476, 508, 544, 580, 620, 664, 712, 764, 820, 880, 944,
     1024],
]
SWB_SHORT = [
    [0, 4, 8, 12, 16, 20, 24, 32, 40, 48, 64, 92, 128],
    [0, 4, 8, 12, 16, 20, 28, 36, 44, 56, 68, 80, 96, 112, 128],
    [0, 4, 8, 12, 16, 20, 24, 28, 36, 44, 52, 64, 76, 92, 108, 128],
    [0, 4, 8, 12, 16, 20, 24, 28, 32, 40, 48, 60, 72, 88, 108, 128],
    [0, 4, 8, 12, 16, 20, 24, 28, 36, 44, 52, 60, 72, 88, 108, 128],
]
RATE_LONG = [0, 0, 1, 2, 2, 3, 4, 4, 5, 5, 5, 6]
RATE_SHORT = [0, 0, 0, 1, 1, 1, 2, 2, 3, 3, 3, 4]
NUM_SWB_LONG = [41, 41, 47, 49, 49, 51, 47, 47, 43, 43, 43, 40]
NUM_SWB_SHORT = [12, 12, 12, 14, 14, 14, 15, 15, 15, 15, 15, 15]
TNS_MAX_BANDS_LONG = [31, 31, 34, 40, 42, 51, 46, 46, 42, 42, 42, 39]
TNS_MAX_BANDS_SHORT = [9, 9, 10, 14, 14, 14, 14, 14, 14, 14, 14, 14]
SAMPLE_RATES = [96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000]

FFT_LONG = 512
POW43_ENTRIES = 1025
POW43_FRACTION = 17


def parse_codebook(text):
    codes = []
    for token in text.split():
        length, word = token.split(":")
        codes.append((int(length), int(word, 16)))
    return codes


def check_codebook(codes):
    assert abs(sum(2.0 ** -length for length, _ in codes) - 1.0) < 1e-12
    words = sorted(format(word, f"0{length}b") for length, word in codes)
    assert all(not b.startswith(a) for a, b in zip(words, words[1:]))


def canonical_order(codes):
    order = sorted(range(len(codes)), key=lambda symbol: (codes[symbol][0], codes[symbol][1]))
    code = 0
    previous = 0
    for symbol in order:
        length = codes[symbol][0]
        code <<= length - previous
        previous = length
        assert codes[symbol][1] == code
        code += 1
    return order


def q31(value):
    return max(-0x7FFFFFFF, min(0x7FFFFFFF, round(value * 2147483648.0)))


def bessel_i0(x):
    total, term, k = 1.0, 1.0, 1
    while term > 1e-20 * total:
        term *= (x / (2 * k)) ** 2
        total += term
        k += 1
    return total


def kbd_rising(length, alpha):
    half = length // 2
    kernel = [bessel_i0(math.pi * alpha * math.sqrt(1.0 - ((n - half / 2) / (half / 2)) ** 2))
              for n in range(half + 1)]
    total = sum(kernel)
    running, rising = 0.0, []
    for n in range(half):
        running += kernel[n]
        rising.append(math.sqrt(running / total))
    return rising


def sine_rising(length):
    return [math.sin(math.pi / length * (n + 0.5)) for n in range(length // 2)]


def twiddles(length, count):
    return [(q31(math.cos(2 * math.pi * (k + 0.125) / length)),
             q31(math.sin(2 * math.pi * (k + 0.125) / length))) for k in range(count)]


def tns_coefficients():
    rows = []
    for bits in (3, 4):
        half = 1 << (bits - 1)
        positive = (half - 0.5) / (math.pi / 2)
        negative = (half + 0.5) / (math.pi / 2)
        row = [q31(math.sin(v / (positive if v >= 0 else negative))) for v in range(-half, half)]
        rows.append(row + [0] * (16 - len(row)))
    return rows


def array(kind, name, values, per_line=8):
    lines = [f"const {kind} {name}[{len(values)}] = {{"]
    for start in range(0, len(values), per_line):
        lines.append("    " + ", ".join(str(v) for v in values[start:start + per_line]) + ",")
    lines.append("};")
    return "\n".join(lines)


def matrix(kind, name, rows, per_line=8):
    width = max(len(row) for row in rows)
    lines = [f"const {kind} {name}[{len(rows)}][{width}] = {{"]
    for row in rows:
        padded = list(row) + [0] * (width - len(row))
        lines.append("    {")
        for start in range(0, width, per_line):
            lines.append("        " + ", ".join(str(v) for v in padded[start:start + per_line]) + ",")
        lines.append("    },")
    lines.append("};")
    return "\n".join(lines)


def main():
    assert len(CODEBOOKS) == 12
    symbols, starts, counts = [], [], []
    for number, text in enumerate(CODEBOOKS):
        codes = parse_codebook(text)
        expected = 121 if number == 0 else [81, 81, 81, 81, 81, 81, 64, 64, 169, 169, 289][number - 1]
        assert len(codes) == expected, (number, len(codes))
        check_codebook(codes)
        starts.append(len(symbols))
        symbols.extend(canonical_order(codes))
        row = [0] * (MAX_CODE_LENGTH + 1)
        for length, _ in codes:
            row[length] += 1
        counts.append(row)
    for rate in range(12):
        assert len(SWB_LONG[RATE_LONG[rate]]) == NUM_SWB_LONG[rate] + 1
        assert len(SWB_SHORT[RATE_SHORT[rate]]) == NUM_SWB_SHORT[rate] + 1
    pow43 = [round(n ** (4.0 / 3.0) * (1 << POW43_FRACTION)) for n in range(POW43_ENTRIES)]
    assert pow43[-1] < 1 << 31
    quarter = [round(2.0 ** (f / 4.0) * (1 << 30)) for f in range(4)]
    fft = [(q31(math.cos(2 * math.pi * j / FFT_LONG)), q31(math.sin(2 * math.pi * j / FFT_LONG)))
           for j in range(FFT_LONG // 2)]
    flat = lambda pairs: [value for pair in pairs for value in pair]
    sections = [
        '#include "aac_tables.h"',
        array("uint16_t", "AAC_HUFFMAN_SYMBOLS", symbols, 12),
        array("uint16_t", "AAC_HUFFMAN_START", starts, 12),
        matrix("uint8_t", "AAC_HUFFMAN_COUNTS", counts, 20),
        matrix("uint16_t", "AAC_SWB_LONG", SWB_LONG, 12),
        matrix("uint8_t", "AAC_SWB_SHORT", SWB_SHORT, 16),
        array("uint8_t", "AAC_RATE_LONG", RATE_LONG, 12),
        array("uint8_t", "AAC_RATE_SHORT", RATE_SHORT, 12),
        array("uint8_t", "AAC_NUM_SWB_LONG", NUM_SWB_LONG, 12),
        array("uint8_t", "AAC_NUM_SWB_SHORT", NUM_SWB_SHORT, 12),
        array("uint8_t", "AAC_TNS_MAX_BANDS_LONG", TNS_MAX_BANDS_LONG, 12),
        array("uint8_t", "AAC_TNS_MAX_BANDS_SHORT", TNS_MAX_BANDS_SHORT, 12),
        array("uint32_t", "AAC_SAMPLE_RATES", SAMPLE_RATES, 6),
        matrix("int32_t", "AAC_TNS_COEFFICIENTS", tns_coefficients(), 4),
        array("uint32_t", "AAC_POW43", pow43, 8),
        array("int32_t", "AAC_QUARTER", quarter, 4),
        array("int32_t", "AAC_SINE_LONG", [q31(v) for v in sine_rising(2048)], 6),
        array("int32_t", "AAC_KBD_LONG", [q31(v) for v in kbd_rising(2048, 4)], 6),
        array("int32_t", "AAC_SINE_SHORT", [q31(v) for v in sine_rising(256)], 6),
        array("int32_t", "AAC_KBD_SHORT", [q31(v) for v in kbd_rising(256, 6)], 6),
        array("int32_t", "AAC_TWIDDLE_LONG", flat(twiddles(2048, 512)), 6),
        array("int32_t", "AAC_TWIDDLE_SHORT", flat(twiddles(256, 64)), 6),
        array("int32_t", "AAC_FFT_TWIDDLE", flat(fft), 6),
    ]
    OUTPUT_C.write_text("\n\n".join(sections) + "\n", newline="\n")
    header = [
        "#pragma once",
        "",
        "#include <stdint.h>",
        "",
        f"extern const uint16_t AAC_HUFFMAN_SYMBOLS[{len(symbols)}];",
        "extern const uint16_t AAC_HUFFMAN_START[12];",
        f"extern const uint8_t AAC_HUFFMAN_COUNTS[12][{MAX_CODE_LENGTH + 1}];",
        f"extern const uint16_t AAC_SWB_LONG[{len(SWB_LONG)}][52];",
        f"extern const uint8_t AAC_SWB_SHORT[{len(SWB_SHORT)}][16];",
        "extern const uint8_t AAC_RATE_LONG[12];",
        "extern const uint8_t AAC_RATE_SHORT[12];",
        "extern const uint8_t AAC_NUM_SWB_LONG[12];",
        "extern const uint8_t AAC_NUM_SWB_SHORT[12];",
        "extern const uint8_t AAC_TNS_MAX_BANDS_LONG[12];",
        "extern const uint8_t AAC_TNS_MAX_BANDS_SHORT[12];",
        "extern const uint32_t AAC_SAMPLE_RATES[12];",
        "extern const int32_t AAC_TNS_COEFFICIENTS[2][16];",
        f"extern const uint32_t AAC_POW43[{POW43_ENTRIES}];",
        "extern const int32_t AAC_QUARTER[4];",
        "extern const int32_t AAC_SINE_LONG[1024];",
        "extern const int32_t AAC_KBD_LONG[1024];",
        "extern const int32_t AAC_SINE_SHORT[128];",
        "extern const int32_t AAC_KBD_SHORT[128];",
        "extern const int32_t AAC_TWIDDLE_LONG[1024];",
        "extern const int32_t AAC_TWIDDLE_SHORT[128];",
        "extern const int32_t AAC_FFT_TWIDDLE[512];",
    ]
    OUTPUT_H.write_text("\n".join(header) + "\n", newline="\n")


if __name__ == "__main__":
    main()
