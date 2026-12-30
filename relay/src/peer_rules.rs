use std::net::{IpAddr, Ipv4Addr, Ipv6Addr, SocketAddr};

use crate::config::Config;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Verdict {
    No,
    Out,
    Inside(u16),
}

/// IPv4 prefixes refused as TURN relay peers (spec requirement 18).
const BLOCKED_V4: &[(u32, u8)] = &[
    (0x0000_0000, 8),  // 0.0.0.0/8       unspecified / "this network"
    (0x0a00_0000, 8),  // 10.0.0.0/8      private (RFC 1918)
    (0x6440_0000, 10), // 100.64.0.0/10   carrier-grade NAT (RFC 6598)
    (0x7f00_0000, 8),  // 127.0.0.0/8     loopback
    (0xa9fe_0000, 16), // 169.254.0.0/16  link-local
    (0xac10_0000, 12), // 172.16.0.0/12   private (RFC 1918)
    (0xc000_0000, 24), // 192.0.0.0/24    IETF protocol assignments / reserved
    (0xc000_0200, 24), // 192.0.2.0/24    documentation (TEST-NET-1)
    (0xc058_6300, 24), // 192.88.99.0/24  deprecated 6to4 relay (reserved)
    (0xc0a8_0000, 16), // 192.168.0.0/16  private (RFC 1918)
    (0xc612_0000, 15), // 198.18.0.0/15   benchmark (RFC 2544)
    (0xc633_6400, 24), // 198.51.100.0/24 documentation (TEST-NET-2)
    (0xcb00_7100, 24), // 203.0.113.0/24  documentation (TEST-NET-3)
    (0xe000_0000, 4),  // 224.0.0.0/4     multicast
    (0xf000_0000, 4),  // 240.0.0.0/4     reserved / broadcast
];

/// IPv6 prefixes refused as TURN relay peers (spec requirement 18).
/// Embedded IPv4 prefixes (`::ffff:`, `64:ff9b::/96`, `2002::/16`) are unwrapped first.
const BLOCKED_V6: &[(u128, u8)] = &[
    (0x0000_0000_0000_0000_0000_0000_0000_0000, 96), // ::/96 unspecified, ::1, deprecated v4-compat
    (0x0064_ff9b_0001_0000_0000_0000_0000_0000, 48), // 64:ff9b:1::/48 local-use NAT64
    (0x0100_0000_0000_0000_0000_0000_0000_0000, 64), // 100::/64 discard-only
    (0x2001_0002_0000_0000_0000_0000_0000_0000, 48), // 2001:2::/48 benchmark
    (0x2001_0db8_0000_0000_0000_0000_0000_0000, 32), // 2001:db8::/32 documentation
    (0xfc00_0000_0000_0000_0000_0000_0000_0000, 7),  // fc00::/7 unique local
    (0xfe80_0000_0000_0000_0000_0000_0000_0000, 10), // fe80::/10 link-local
    (0xfec0_0000_0000_0000_0000_0000_0000_0000, 10), // fec0::/10 deprecated site-local
    (0xff00_0000_0000_0000_0000_0000_0000_0000, 8),  // ff00::/8 multicast
];

#[derive(Debug, Clone)]
pub struct PeerRules {
    self_ip: Option<IpAddr>,
    pub allow_private: bool,
}

impl PeerRules {
    pub fn new(self_ip: Option<IpAddr>, allow_private: bool) -> Self {
        Self {
            self_ip: self_ip.filter(|ip| !ip.is_unspecified()).map(canonical_ip),
            allow_private,
        }
    }

    pub fn from_config(config: &Config) -> Self {
        Self::new(config.node_public_ip, config.allow_private_peers)
    }

    pub fn is_self(&self, ip: IpAddr) -> bool {
        self.self_ip == Some(canonical_ip(ip))
    }

    /// Evaluate whether a TURN relay may forward to `addr`.
    /// Callers handling `Verdict::Inside(port)` must confirm `port` belongs to a living allocation;
    /// otherwise drop the packet (or send `Out` when `allow_private` is enabled).
    pub fn allows(&self, addr: SocketAddr) -> Verdict {
        let ip = canonical_ip(addr.ip());
        let port = addr.port();

        if self.self_ip == Some(ip) {
            if port >= 1024 {
                return Verdict::Inside(port);
            }
            return if self.allow_private {
                Verdict::Out
            } else {
                Verdict::No
            };
        }

        if self.allow_private {
            return Verdict::Out;
        }
        if port < 1024 {
            return Verdict::No;
        }
        if is_public_ip(ip) {
            Verdict::Out
        } else {
            Verdict::No
        }
    }
}

/// Unwrap IPv6 addresses that carry an embedded IPv4 address (`::ffff:`, `64:ff9b::/96`, `2002::/16`).
pub fn canonical_ip(ip: IpAddr) -> IpAddr {
    match ip {
        IpAddr::V4(v4) => IpAddr::V4(v4),
        IpAddr::V6(v6) => embedded_v4(v6).map_or(IpAddr::V6(v6), IpAddr::V4),
    }
}

/// Return true if `ip` is globally routable under the peer prefix tables.
pub fn is_public_ip(ip: IpAddr) -> bool {
    match canonical_ip(ip) {
        IpAddr::V4(v4) => is_public_v4(v4),
        IpAddr::V6(v6) => is_public_v6(v6),
    }
}

fn embedded_v4(v6: Ipv6Addr) -> Option<Ipv4Addr> {
    if let Some(v4) = v6.to_ipv4_mapped() {
        return Some(v4);
    }
    let s = v6.segments();
    // NAT64 well-known prefix 64:ff9b::/96
    if s[0] == 0x0064 && s[1] == 0xff9b && s[2] == 0 && s[3] == 0 && s[4] == 0 && s[5] == 0 {
        return Some(v4_from_segments(s[6], s[7]));
    }
    // 6to4 prefix 2002::/16
    if s[0] == 0x2002 {
        return Some(v4_from_segments(s[1], s[2]));
    }
    None
}

fn v4_from_segments(hi: u16, lo: u16) -> Ipv4Addr {
    let h = hi.to_be_bytes();
    let l = lo.to_be_bytes();
    Ipv4Addr::new(h[0], h[1], l[0], l[1])
}

fn is_public_v4(v4: Ipv4Addr) -> bool {
    let bits = u32::from(v4);
    !BLOCKED_V4.iter().any(|&(net, prefix)| {
        let mask = u32::MAX << (32 - prefix);
        (bits & mask) == net
    })
}

fn is_public_v6(v6: Ipv6Addr) -> bool {
    let bits = u128::from(v6);
    !BLOCKED_V6.iter().any(|&(net, prefix)| {
        let mask = u128::MAX << (128 - prefix);
        (bits & mask) == net
    })
}
