"""A leyline for a test, on this machine only: with a state, accounts and ports of its own, and new characters on it.

For tools/fleet and tools/check-leyline. The server is somebody else's program, https://github.com/Shard/leyline, and
these variables say where it is:

  LEYLINE                          the server's program
  LEYLINE_DATA, LEYLINE_CONTENT    as for leyline
  LEYLINE_MODS                     as for leyline, and it goes without

Whatever is started here is ended by its process ID.
"""
import importlib.machinery, importlib.util, os, signal, socket, subprocess, sys, time

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.dont_write_bytecode = True
loader = importlib.machinery.SourceFileLoader("playrealm", HERE + "/tools/play-realm")
# What plays on a realm that is there already: `Port`, `launch` and more are of use here too.
P = importlib.util.module_from_spec(importlib.util.spec_from_loader("playrealm", loader))
loader.exec_module(P)

NEEDS = ("LEYLINE", "LEYLINE_DATA", "LEYLINE_CONTENT")


def lacking(*more):
    """Which of the variables that a test needs aren't set."""
    return [name for name in (*NEEDS, *more) if not os.environ.get(name)]


def named(prefix, i):
    """The name of character `i`. Names have letters only."""
    return prefix + "".join(chr(97 + i // 26**k % 26) for k in range(3))


def free_ports(count):
    """Ports that nobody listens on. They are below those that a system gives to outgoing connections, so none is taken before we use it."""
    found, at = [], 14000 + os.getpid() * 100 % 1000
    for port in [*range(at, 15000), *range(14000, at)]:
        with socket.socket() as s:
            try:
                s.bind(("127.0.0.1", port))
            except OSError:
                continue
        found.append(port)
        if len(found) == count:
            return found
    raise RuntimeError(f"there are no {count} free ports from 14000 to 14999")


def stop(process, seconds=60):
    """Asks a program to end, and says what was wrong with that, or None."""
    if process.poll() is None:
        process.send_signal(signal.SIGTERM)
        try:
            process.wait(seconds)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()
            return "had to be killed"
    return f"ended with {process.returncode}" if process.returncode else None


class Leyline:
    def __init__(self, folder, port, world_port):
        """`folder` gets the state and the log. Accounts and characters are in the state."""
        self.state, self.log, self.port, self.process = folder + "/state", folder + "/realm.log", port, None
        self.address = f"127.0.0.1:{port}"
        self.env = dict(os.environ, LEYLINE_LISTEN="127.0.0.1", LEYLINE_LOGIN_PORT=str(port), LEYLINE_WORLD_PORT=str(world_port), LEYLINE_COMMANDS="1")

    def make_accounts(self, names, password, state=None):
        """One at a time: it can't make more at once. Nor can it while it runs."""
        env = dict(self.env, LEYLINE_STATE=state or self.state, LEYLINE_PASSWORD=password)
        for name in names:
            made = subprocess.run([os.environ["LEYLINE"], "account", name], env=env, capture_output=True, text=True)
            if made.returncode:
                raise RuntimeError(f"no account {name}: {made.stderr[-400:]}")

    def start(self):
        with open(self.log, "w") as log:
            self.process = subprocess.Popen([os.environ["LEYLINE"], "serve"], env=dict(self.env, LEYLINE_STATE=self.state), stdout=log, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL)
        end = time.time() + 120
        while "login on" not in self.said():
            if self.process.poll() is not None or time.time() > end:
                raise RuntimeError("the realm doesn't start: " + self.said()[-800:])
            time.sleep(0.05)

    def said(self):
        with open(self.log, errors="replace") as log:
            return log.read()


def make_character(port, name, race, kind, tries=1, patience=60):
    """Makes a character on an empty account whose control port this is, and waits until it is on the list."""
    port.till(lambda: (lambda s: s["state"] == "CharSelect" and s["ui_ready"])(port.get("/status")), 120, "no character screen")
    for left in reversed(range(tries)):
        made = port.lua(f"return Character.create{{ name = '{name}', race = '{race}', class = '{kind}' }}")
        try:
            return port.till(lambda: name in [c["name"] for c in port.lua("return Character.list()")[0]], patience, f"not made ({made})")
        except RuntimeError:
            if not left:
                raise


def enter_world(port, name):
    port.lua(f"return Character.enter('{name}')")
    port.till(lambda: port.get("/status")["in_world"], 120, "not in the world")
