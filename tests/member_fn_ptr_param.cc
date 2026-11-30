struct SerialArena;

struct ChunkList {
  void AddFallback(void* elem, void (*destructor)(void*), SerialArena& arena);
  static void Static(void (*destructor)(void*));
};

void ChunkList::AddFallback(void* elem, void (*destructor)(void*),
                            SerialArena& arena) {
  (void)elem;
  (void)destructor;
  (void)arena;
}

void ChunkList::Static(void (*destructor)(void*)) {
  (void)destructor;
}
