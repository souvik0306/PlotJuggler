#include <sol/sol.hpp>
#include <memory>

struct Noncopyable
{
  Noncopyable() = default;
  Noncopyable(const Noncopyable&) = delete;
};

int main()
{
  int first = 1;
  int second = 2;
  sol::optional<int&> reference;
  if (&reference.emplace(first) != &first || &*reference != &first) return 1;
  if (&reference.emplace(second) != &second || &*reference != &second) return 2;
  if (first != 1 || second != 2) return 3;
  *reference = 3;
  if (first != 1 || second != 3) return 4;
  reference.reset();
  if (reference) return 5;
  if (&reference.emplace(first) != &first) return 6;

  const int constant = 4;
  sol::optional<const int&> const_reference;
  if (&const_reference.emplace(constant) != &constant) return 7;

  Noncopyable object;
  sol::optional<Noncopyable&> object_reference;
  if (&object_reference.emplace(object) != &object) return 8;
  return 0;
}
