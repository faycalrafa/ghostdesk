use std::io;
use std::net::{Ipv4Addr, SocketAddr, SocketAddrV4, UdpSocket};

/// Optional inclusive UDP port range (`1024 <= min <= max`) for relay allocations.
#[derive(Debug, Clone, Copy, Default, PartialEq, Eq)]
pub struct PortRange {
    range: Option<(u16, u16)>,
}

impl PortRange {
    pub fn new(min: u16, max: u16) -> Option<Self> {
        (min >= 1024 && min <= max).then_some(Self {
            range: Some((min, max)),
        })
    }

    pub fn from_opts(min: Option<u16>, max: Option<u16>) -> Self {
        match (min, max) {
            (Some(a), Some(b)) if a >= 1024 && a <= b => Self {
                range: Some((a, b)),
            },
            _ => Self { range: None },
        }
    }

    pub fn unbounded() -> Self {
        Self { range: None }
    }

    pub fn bounds(&self) -> Option<(u16, u16)> {
        self.range
    }

    /// Bind a UDP socket within the configured range, trying each port once from a random start.
    /// Without a range, binds `0.0.0.0:0`.
    pub fn bind(&self) -> io::Result<UdpSocket> {
        let Some((min, max)) = self.range else {
            return UdpSocket::bind(SocketAddr::V4(SocketAddrV4::new(Ipv4Addr::UNSPECIFIED, 0)));
        };
        let span = (max as usize) - (min as usize) + 1;
        let start = random_usize() % span;
        let mut last_err = None;
        for offset in 0..span {
            let port = min + ((start + offset) % span) as u16;
            let addr = SocketAddr::V4(SocketAddrV4::new(Ipv4Addr::UNSPECIFIED, port));
            match UdpSocket::bind(addr) {
                Ok(sock) => return Ok(sock),
                Err(e) => last_err = Some(e),
            }
        }
        Err(last_err.unwrap_or_else(|| io::Error::new(io::ErrorKind::AddrInUse, "no free port")))
    }

    /// Bind a non-blocking Tokio UDP socket within the configured range.
    pub fn bind_tokio(&self) -> io::Result<tokio::net::UdpSocket> {
        let sock = self.bind()?;
        sock.set_nonblocking(true)?;
        tokio::net::UdpSocket::from_std(sock)
    }
}

fn random_usize() -> usize {
    let mut bytes = [0u8; 4];
    let _ = getrandom::getrandom(&mut bytes);
    u32::from_ne_bytes(bytes) as usize
}
