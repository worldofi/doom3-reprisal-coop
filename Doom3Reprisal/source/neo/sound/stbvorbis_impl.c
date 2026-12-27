// this source file includes the implementation of stb_vorbis
// having it in a separate source file allows optimizing it in debug builds (for faster load times)
// without hurting the debugability of the source files it's used in

// (I'm doing this instead of renaming stb_vorbis.h to stb_vorbis.c so the configuration
//  like STB_VORBIS_BIG_ENDIAN etc can be done here in code)

#if D3_IS_BIG_ENDIAN
  #define STB_VORBIS_BIG_ENDIAN
#endif
// The optional combat music reader also supports local Ogg files via
// miniaudio's file and callback paths. Game assets still decode from memory.
#include "stb_vorbis.h"
