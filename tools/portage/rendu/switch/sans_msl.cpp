// gcn-recompiler sait aussi écrire du MSL, sans objet ici : ses deux points d'entrée ne font rien.
#include "api/gcn_msl.h"
namespace GcnMsl {
bool Convert(const std::vector<uint32_t>&, const gcn_msl_options&, std::string&, std::string&, Bindings*, const std::vector<uint32_t>*, const StageVariant*, TessLayout*) { return false; }
SpirvScan ScanSpirv(std::span<const uint32_t>) { return {}; }
}
