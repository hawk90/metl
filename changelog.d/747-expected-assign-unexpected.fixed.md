- Assigning an `unexpected<G>` to an `expected<T, E>` always assigns the error, as for
  `std::expected` (#747). For a `T` built from anything (`std::any`, a type with a template
  constructor), a non-const lvalue `unexpected` or a `const` rvalue one picked the value assignment
  and left the expected holding a value. A `const` lvalue and a non-const rvalue were already right.
  **Silent change, towards correct:** such code now compiles the same and stores the error. A `T`
  that cannot be built from an `unexpected` is not affected.
