#!/usr/bin/env python3
"""
name: reach_net
summary: Part of reach-e2e (imported by it, not run alone): named network namespaces joined by veth pairs and bridges, a router with NAT, and hosts of nearby-e2e inside them.
params: none; `reach-e2e.py` builds one Net for each story, inside its own `unshare`
effects: exec; namespaces, links and nft rules that end with the surrounding `unshare`; host files in the folder that reach-e2e gives
example: python3 .blocks/reach-e2e.py --bin linux/build-hooks/ghostdesk-cli
"""
import importlib.util, os, subprocess, sys
from pathlib import Path

LAN = "lan"  # interfaces of the hosts; the test build takes these for real ones

sys.path.insert(0, str(Path(__file__).resolve().parent))  # nearby-e2e imports its own helper
_spec = importlib.util.spec_from_file_location("nearby_e2e", Path(__file__).resolve().parent / "nearby-e2e.py")
e2e = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(e2e)


def sh(*args, typed=None):
    r = subprocess.run([str(a) for a in args], input=typed, capture_output=True, text=True, timeout=20)
    if r.returncode: raise RuntimeError(f"{' '.join(map(str, args))}: {r.stderr.strip()}")
    return r.stdout


class Host(e2e.Host):
    """A nearby-e2e host inside a namespace, named after its part in the story."""

    def __init__(self, binary, home, ns, name):
        super().__init__(binary, home, 17682)
        self.netns = f"/run/netns/{ns}"
        self.env["GHOSTDESK_TEST_LAN_IF"] = LAN
        self.enter = ["nsenter", f"--net={self.netns}"]
        self.wrap = [*self.enter, "unshare", "-u", "sh", "-c", f'hostname {name}; exec "$@"', "sh"]

    def argv(self, *args): return [*self.enter, *super().argv(*args)]

    def http(self, *args, **more):
        """Asks from inside the namespace: a thread may be in another one than the rest."""
        ours, theirs = os.open("/proc/thread-self/ns/net", os.O_RDONLY), os.open(self.netns, os.O_RDONLY)
        try:
            os.setns(theirs, os.CLONE_NEWNET)
            try: return super().http(*args, **more)
            finally: os.setns(ours, os.CLONE_NEWNET)
        finally:
            os.close(ours); os.close(theirs)

    def names(self): return sorted(d["name"] for d in self.state()["devices"])


class Net:
    """The networks of one story. Every namespace starts with the story's name."""

    def __init__(self, story, binary, folder):
        self.story, self.binary, self.folder, self.ports, self.links, self.made, self.hosts = story, binary, folder, {}, 0, set(), []

    def run(self, ns, *args, typed=None): return sh("nsenter", f"--net=/run/netns/{self.story}-{ns}", *args, typed=typed)

    def ns(self, name):
        if name not in self.made:
            sh("ip", "netns", "add", f"{self.story}-{name}")
            self.run(name, "ip", "link", "set", "lo", "up")
            self.made.add(name)
        return name

    def switch(self, name):
        """One network segment: a bridge in a namespace of its own, which floods multicast."""
        self.ns(name)
        self.run(name, "ip", "link", "add", "br0", "type", "bridge", "mcast_snooping", "0")
        self.run(name, "ip", "link", "set", "br0", "up")
        return name

    def link(self, ns, address, switch, interface=None):
        """Plugs `ns` into `switch` with the address `a.b.c.d/n`."""
        self.ns(ns)
        interface = interface or f"{LAN}{sum(1 for x in self.ports if x[0] == ns)}"
        self.links += 1
        port = f"p{self.links}"
        sh("ip", "link", "add", interface, "netns", f"{self.story}-{ns}", "type", "veth", "peer", "name", port, "netns", f"{self.story}-{switch}")
        self.run(switch, "ip", "link", "set", port, "master", "br0", "up")
        self.run(ns, "ip", "addr", "add", address, "brd", "+", "dev", interface)
        self.run(ns, "ip", "link", "set", interface, "up")
        self.ports[(ns, interface)] = address

    def route(self, ns, via): self.run(ns, "ip", "route", "add", "default", "via", via)

    def forward(self, ns): self.run(ns, "sysctl", "-qw", "net.ipv4.ip_forward=1")

    def nat(self, ns, out):
        """A home router: what leaves through `out` carries the router's address."""
        self.forward(ns)
        self.run(ns, "nft", "-f", "-", typed=f'table ip nat {{\n chain post {{\n  type nat hook postrouting priority 100;\n  oifname "{out}" masquerade\n }}\n}}\n')

    def no_multicast(self, ns):
        self.run(ns, "nft", "-f", "-", typed="table ip quiet {\n chain in {\n  type filter hook input priority 0;\n  ip daddr 224.0.0.0/4 drop\n }\n}\n")

    def host(self, ns):
        h = Host(self.binary, self.folder / self.story / ns, f"{self.story}-{ns}", ns)
        self.hosts.append(h)
        return h

    def close(self):
        for h in list(self.hosts):
            if h.proc: h.proc.kill(); h.proc.wait()
