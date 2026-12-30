# Your own Lightsout server

> **Use 0.3.0 or newer.** Versions up to 0.2.0 pass packets to private addresses beside the server, let in every device, and have no limit for a device. Do not put them on a public address.

You need a server with a public IPv4 address and a name that points to it (an `A` record; with Cloudflare "DNS only").

## Ports

| Port | For | Open to |
|---|---|---|
| TCP 80 | getting the certificate | everybody |
| TCP 443 | server, mailbox, and the relay where UDP is blocked | everybody |
| UDP 3478 | the relay | everybody |
| UDP 49160–49415 | the relay's connections | everybody |
| TCP 8080 | the program itself | **nobody**: only this machine |

Open them in the provider's firewall as well. Docker opens its ports past `ufw`; that is why 8080 is bound to 127.0.0.1 below.

## Settings: `.env`, readable by you only

```
NODE_PUBLIC_IP=your.server.ip
PUBLIC_URL=https://relay.example.com
MASTER_ID=home-1
NODE_REGION=eu
ACCESS=owner
SETUP_CODE=            # openssl rand -hex 16
ADMIN_TOKEN=           # openssl rand -hex 32
```

`docker compose up -d` starts the program and Caddy, which gets and renews the certificate.

## Make it yours

In the app: `Settings → Over the internet → Servers → Add a server`, with this link:

`lightsout://server?v=1&u=wss%3A%2F%2Frelay.example.com%2Fws&c=<SETUP_CODE>`

The first device that uses the code owns the server. Your other devices and your friends are let in by themselves. Then take `SETUP_CODE` out of `.env`.

## Who is let in

| `ACCESS` | Who | Use it for |
|---|---|---|
| `owner` (default) | your devices, and your friends unless you switch that off | almost everybody |
| `invite` | also whoever has an invitation of yours | a club, a family |
| `public` | every device | only if you want to serve strangers and pay for it |

## Limits

| | Yours and friends' | `public` | Setting |
|---|---|---|---|
| Speed of a device, each way | 20 Mbit/s | 4 | `DEVICE_MBIT` |
| Traffic of a device in a month | 50 GB | 5 | `DEVICE_MONTH_GB` |
| Relay connections of a device | 8 | 4 | `DEVICE_ALLOCATIONS` |
| The whole server in a month | 500 GB | 500 GB | `MONTH_GB` |
| The whole server at once | 200 Mbit/s | 200 | `MAX_MBIT` |

Your provider counts about twice what is counted here, because every byte comes in and goes out. Direct connections between devices cost nothing.

## What it sees, and what it does not

> **Your server can see** the internet address and the device ID of every connected device; which devices send each other a knock or leave a message; which addresses use the relay, when, for how long and how many bytes. With the owner's list it also knows which devices are yours and which are friends'.
> **It cannot see** names, messages, files, screens, sound, or what a connection is used for.
> **It keeps** the list of allowed devices, this month's and last month's byte counts, and sealed messages for up to 48 hours.
> **Its log has** none of this: no addresses, no device IDs, no names.

Caddy writes no access log unless you add `log` to its file. Do not add it.

## Check

`https://relay.example.com/healthz` says `"status":"ok"`. The app shows the server as `Connected`.

`/admin` is closed from outside. From your computer: `ssh -L 8080:127.0.0.1:8080 you@server`, then `http://127.0.0.1:8080/admin`.
