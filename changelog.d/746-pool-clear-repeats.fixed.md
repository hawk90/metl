- `object_pool::clear`, `handle_pool::clear` and both pools' destructors destroy an object that a
  destructor emplaces while they run (#746). They made one pass, so an object emplaced into a slot
  the pass had already cleared survived `clear()` and was never destroyed when the pool itself was.
  The passes now repeat until one finds nothing live; a destructor that always emplaces another
  never lets them return, as with `fixed_vector::clear`.
