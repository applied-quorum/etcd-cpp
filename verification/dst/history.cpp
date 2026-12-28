// Small line protocol for the differential runner. Keys and values are
// nonempty alphanumeric tokens. Revision 1 is the initial empty snapshot.
#include "store.hpp"

#include <iostream>
#include <sstream>

using namespace dst;
using namespace std::chrono_literals;

int main() {
  Store store;
  Expiry expiry{};
  std::string line;
  while (std::getline(std::cin, line)) {
    std::istringstream in(line);
    in.exceptions(std::ios::failbit | std::ios::badbit);
    std::string op, key, value;
    Number rev;
    in >> op;
    std::ostringstream out;
    try {
      if (op == "put") {
        in >> key >> value;
        store.commit({{key, value}});
      } else if (op == "del") {
        in >> key;
        store.commit({{key, {}}});
      } else if (op == "txn") {
        in >> rev;
        out << ' ' << store.txn("a", rev, {{"a", "X"}, {"b", "Y"}});
      } else if (op == "get") {
        in >> rev;
        for (const auto& c : store.range("a", "z", rev))
          out << ' ' << c.key << '/' << *c.value << '/' << c.created << '/'
              << c.modified << '/' << c.version;
      } else if (op == "watch") {
        in >> rev;
        for (const auto& [batch, changes] : store.watch(rev))
          for (const auto& c : changes)
            out << ' ' << batch << '/' << c.key << '/' << c.value.value_or("-");
      } else if (op == "compact") {
        in >> rev;
        store.compact(rev);
      } else if (op == "lease") {
        expiry = store.grant(7, 2s, 0s);
        store.commit({{"l", "live", 7}});
      } else if (op == "expire") {
        if (!store.expire(expiry, expiry.due)) return 2;
      } else return 2;
      std::cout << store.head() << out.str() << '\n';
    } catch (const Compacted&) {
      std::cout << "compacted\n";
    }
  }
}
