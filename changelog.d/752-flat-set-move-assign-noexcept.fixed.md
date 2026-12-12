- `flat_set` move assignment is `noexcept` whenever the key's move constructor is (and the
  comparator's move assignment), as its move constructor and `flat_map`'s move assignment are
  (#752). It also required a nothrow move *assignment* of the key, which it never performs.
