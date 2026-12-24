// Only the historical entry point is present. Never deploy this fixture.
extern "C" __declspec(dllexport) const void* LO_GetApi(unsigned) { return nullptr; }
