# syntax=docker/dockerfile:1.7

FROM rust:1.86-alpine AS deps
WORKDIR /app

RUN apk add --no-cache musl-dev gcc ca-certificates binutils

COPY Cargo.toml masters.json ./
RUN TARGET="$(rustc -vV | awk '/^host:/ { print $2 }')" && \
    mkdir -p src && \
    printf 'fn main() {}\n' > src/main.rs && \
    printf '' > src/lib.rs && \
    printf '<!doctype html><title>stub</title>\n' > src/admin_ui.html && \
    RUSTFLAGS="-C target-feature=+crt-static" \
    cargo build --release --target "$TARGET" && \
    rm -rf src

FROM deps AS builder
COPY src ./src
COPY tests ./tests
RUN TARGET="$(rustc -vV | awk '/^host:/ { print $2 }')" && \
    touch src/lib.rs src/main.rs && \
    RUSTFLAGS="-C target-feature=+crt-static" \
    cargo build --release --target "$TARGET" && \
    mkdir -p /out /data && chown 10001:10001 /data && \
    cp "target/$TARGET/release/lightsout-relay" /out/lightsout-relay && \
    echo "=== Static link check (ldd) ===" && \
    (ldd /out/lightsout-relay 2>&1 || true) && \
    echo "=== ELF NEEDED check (readelf) ===" && \
    ! readelf -d /out/lightsout-relay | grep -q '(NEEDED)'

FROM builder AS test
RUN TARGET="$(rustc -vV | awk '/^host:/ { print $2 }')" && \
    rustup component add clippy && \
    cargo clippy --all-targets -- -D warnings && \
    cargo test --target "$TARGET"

FROM scratch AS bin
COPY --from=builder /out/lightsout-relay /lightsout-relay

FROM scratch AS runtime
LABEL org.opencontainers.image.title="lightsout-relay" \
      org.opencontainers.image.description="Ultra-minimal static Rust STUN/TURN & WebSocket signaling micro-server for Lightsout P2P." \
      org.opencontainers.image.url="https://faycalrafa.github.io/ghostdesk/" \
      org.opencontainers.image.source="https://github.com/faycalrafa/ghostdesk" \
      org.opencontainers.image.licenses="AGPL-3.0-only" \
      org.opencontainers.image.version="0.3.0"

COPY --from=builder /etc/ssl/certs/ca-certificates.crt /etc/ssl/certs/ca-certificates.crt
COPY --from=builder /out/lightsout-relay /lightsout-relay
COPY --from=builder --chown=10001:10001 /data /data

USER 10001:10001
EXPOSE 8080/tcp 3478/udp
ENTRYPOINT ["/lightsout-relay"]
