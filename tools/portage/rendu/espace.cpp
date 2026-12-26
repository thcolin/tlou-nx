// Ce que deko3d sait et n'expose pas : l'espace d'adresses du GPU qu'il a ouvert, et la cause d'une panne. En-têtes de deko3d 0.5.0 (zlib).
// Compilé avec -fno-access-control : l'état et le canal de la file sont privés.
#include <stdio.h>
#include "dk_device.h"
#include "dk_queue.h"
NvAddressSpace* EspaceGpu(DkDevice d) { return d->getAddrSpace(); }
void CausePanne(DkQueue q, char* o, size_t n) {
    NvError e{};
    if (q->m_state != dk::detail::Queue::Error) snprintf(o, n, "aucune erreur signalée, le GPU tourne sans finir");
    else if (R_FAILED(nvGpuChannelGetErrorInfo(&q->m_gpuChannel, &e))) snprintf(o, n, "cause non donnée");
    else switch (e.type) {
    case 1: snprintf(o, n, "adresse interdite 0x%02x%08x en %s (0x%08x)", e.info[1], e.info[2], e.info[3] == 2 ? "écriture" : "lecture", e.info[0]); break;
    case 2: snprintf(o, n, "commande refusée [%04x:%03x] = 0x%08x (0x%08x)", e.info[4], (e.info[1] & 0xFFFF) / 4, e.info[3], e.info[0]); break;
    case 3: snprintf(o, n, "liste de commandes refusée"); break;
    case 4: snprintf(o, n, "délai du GPU dépassé"); break;
    default: snprintf(o, n, "type %u (0x%08x 0x%08x 0x%08x)", e.type, e.info[0], e.info[1], e.info[2]);
    }
}
void Condamner(DkQueue q) { q->m_state = dk::detail::Queue::Error; } // dkQueueDestroy n'attendra plus un GPU qui ne répond pas
extern "C" int sceKernelIsNeoMode(void) { return 0; } // PS4 de base, demandé par le décodage GNM
