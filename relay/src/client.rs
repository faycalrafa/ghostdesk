use std::fmt;
use std::net::{IpAddr, SocketAddr};
use std::sync::Arc;

use axum::body::Bytes;
use tokio::net::UdpSocket;
use tokio::sync::{mpsc, OwnedSemaphorePermit, Semaphore};

/// Maximum queued bytes waiting to be written to a WebSocket tunnel client (R25).
pub const TUNNEL_QUEUE_BYTES: usize = 256 * 1024;

/// Maximum binary WebSocket message size on `/relay` (R25).
pub const MAX_TUNNEL_FRAME: usize = 1500;

/// Port reported in `XOR-MAPPED-ADDRESS` when a tunnel client has no UDP port.
pub const TUNNEL_DEFAULT_PORT: u16 = 9;

/// Bounded message slot count; byte semaphore enforces the real 256 KiB cap.
pub const TUNNEL_QUEUE_SLOTS: usize = 4096;

#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub enum ClientId {
    Udp(SocketAddr),
    Tunnel(u64),
}

impl fmt::Display for ClientId {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Self::Udp(addr) => write!(f, "{addr}"),
            Self::Tunnel(id) => write!(f, "tunnel:{id}"),
        }
    }
}

/// Outbound packet carrying its byte-budget permit until the writer finishes sending it.
pub struct TunnelPacket {
    pub data: Bytes,
    pub _permit: OwnedSemaphorePermit,
}

#[derive(Clone)]
pub struct TunnelTx {
    tx: mpsc::Sender<TunnelPacket>,
    budget: Arc<Semaphore>,
    mapped: SocketAddr,
}

impl TunnelTx {
    pub fn new(tx: mpsc::Sender<TunnelPacket>, budget: Arc<Semaphore>, client_ip: IpAddr) -> Self {
        Self {
            tx,
            budget,
            mapped: SocketAddr::new(client_ip, TUNNEL_DEFAULT_PORT),
        }
    }

    pub fn mapped_addr(&self) -> SocketAddr {
        self.mapped
    }

    pub fn try_send(&self, data: &[u8]) -> bool {
        let Ok(len) = u32::try_from(data.len()) else {
            return false;
        };
        let Ok(permit) = Arc::clone(&self.budget).try_acquire_many_owned(len) else {
            return false;
        };
        self.tx
            .try_send(TunnelPacket {
                data: Bytes::copy_from_slice(data),
                _permit: permit,
            })
            .is_ok()
    }
}

#[derive(Clone)]
pub enum Reply {
    Udp(Arc<UdpSocket>, SocketAddr),
    Tunnel(TunnelTx),
}

impl Reply {
    pub fn mapped_addr(&self) -> SocketAddr {
        match self {
            Self::Udp(_, addr) => *addr,
            Self::Tunnel(tx) => tx.mapped_addr(),
        }
    }

    pub async fn send(&self, data: &[u8]) -> Result<(), ()> {
        match self {
            Self::Udp(sock, addr) => sock.send_to(data, *addr).await.map(|_| ()).map_err(|_| ()),
            Self::Tunnel(tx) => {
                if tx.try_send(data) {
                    Ok(())
                } else {
                    Err(())
                }
            }
        }
    }
}
