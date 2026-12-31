// Lookup switches to the function's namespace after the qualified name,
// including when deciding whether the first argument starts a parameter list.
namespace Ipv4 {
struct IfConfig { int addr; };
int set_ifconfig(const char*, const IfConfig&);
}

namespace Ipv6 {
struct IfConfig { int prefix; };
IfConfig* get_ifconfig(IfConfig*);
}

int Ipv4::set_ifconfig(const char*, const IfConfig& cfg) {
  return cfg.addr;
}

auto Ipv6::get_ifconfig(IfConfig* cfg) -> IfConfig* {
  return cfg;
}

// The next declaration is back at global scope.
struct IfConfig { int other; };

int main() {
  Ipv4::IfConfig v4{4};
  Ipv6::IfConfig v6{6};
  IfConfig local{10};
  return Ipv4::set_ifconfig("eth0", v4) + Ipv6::get_ifconfig(&v6)->prefix
         != local.other;
}
