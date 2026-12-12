- `static_unordered_map` accepts a mapped type that can neither copy nor move (#751). Its
  tombstone rebuild was chosen at run time, so the code that moves elements was compiled for
  every mapped type; it is now left out at compile time, as the header already said, and such a
  map reuses tombstones without reclaiming them. `static_unordered_set` still needs a movable key:
  it converts the key into a local first (#178).
