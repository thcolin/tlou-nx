// L'espace d'adresses du GPU que deko3d a ouvert : il n'a pas de fonction pour le demander. En-têtes de deko3d 0.5.0 (zlib).
#include "dk_device.h"
NvAddressSpace* EspaceGpu(DkDevice d) { return d->getAddrSpace(); }
extern "C" int sceKernelIsNeoMode(void) { return 0; } // PS4 de base, demandé par le décodage GNM
