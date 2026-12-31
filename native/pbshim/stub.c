// Empty libraries with the names the game asks for (libX11.so.6, libGL.so.1, ...): the real
// functions are in pbshim.so, which is preloaded.
int pbshim_stub;
