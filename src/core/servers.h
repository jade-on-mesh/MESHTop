// Public CoreScope analyzers run by local meshes, for the server pickers (phone settings page and the panel's
// SETTINGS tab). Upstream's list (checked against MESHtop's API, Nov 2026), with CascadiaMesh first: this
// fork's default.
#pragma once

namespace st {

struct KnownServer {
  const char *url, *name;
};
inline constexpr KnownServer KNOWN_SERVERS[] = {
    {"https://analyzer.cascadiamesh.org", "CascadiaMesh (Pacific Northwest: Seattle, Portland, Eugene)"},
    {"https://corescope.chicagolandmesh.org", "Chicagoland Mesh (Chicago, IL)"},
    {"https://corescope.mspmesh.org", "MSP Mesh (Minneapolis-St. Paul, MN)"},
    {"https://analyzer.meshcore.cz", "MeshCore CZ (Czech Republic)"},
    {"https://core.eastmesh.au", "EastMesh (East Coast Australia)"},
};

}  // namespace st
