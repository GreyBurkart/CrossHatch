"""Run the live protocol test with disposable state and loopback-only listeners."""
import argparse
import json
import pathlib
import socket
import sqlite3
import subprocess
import tempfile
import time

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--resources', type=pathlib.Path, required=True,
                    help='Verified Companion 5.1.1 app Contents/Resources directory')
args = parser.parse_args()
resources = args.resources.resolve()
if not (resources / 'BUILD').read_text().strip().startswith('5.1.1+'):
    parser.error('This fixture requires Companion 5.1.1')
node = resources / 'node-runtimes/node26/bin/node'
root = pathlib.Path(__file__).resolve().parents[2]
if not (root / 'build/companion-probe').exists():
    parser.error('Build the native CMake targets first')
for port in (18000, 17622, 17623, 16759):
    with socket.socket() as check:
        check.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        check.bind(('127.0.0.1', port))

with tempfile.TemporaryDirectory(prefix='crosshatch-companion-') as temporary:
    directory = pathlib.Path(temporary)
    state = directory / 'config/v5.1'
    state.mkdir(parents=True)
    with sqlite3.connect(state / 'db.sqlite') as db:
        for table in ('main', 'controls', 'cloud', 'custom_variables', 'connections', 'pages',
                      'surfaces', 'surface_groups', 'surfaces_remote', 'image_library', 'api_keys'):
            db.execute(f'CREATE TABLE {table} (id STRING UNIQUE, value STRING)')
        config = dict(usb_hotplug=False, auto_enable_discovered_surfaces=False,
                      mdns_announcements_enabled=False, installName='CrossHatch isolated test',
                      tcp_enabled=True, tcp_listen_port=16759, udp_enabled=False,
                      osc_enabled=False, emberplus_enabled=False, rest_api_enabled=True,
                      detailed_data_collection=False, setup_wizard=3)
        db.executemany('INSERT INTO main VALUES (?, ?)',
                       [('page_config_version', '17'), ('userconfig', json.dumps(config))])
    binding = directory / 'bind.mjs'
    binding.write_text("""import net from 'node:net';
const listen = net.Server.prototype.listen;
net.Server.prototype.listen = function (...args) {
  if (typeof args[0] === 'number') {
    if (args[0] === 16622) args[0] = 17622;
    if (args[0] === 16623) args[0] = 17623;
    if (typeof args[1] === 'string') args[1] = '127.0.0.1';
  }
  return listen.apply(this, args);
};
""")
    # Only listener binding changes; all protocol and REST code is the packaged build.
    log_path = pathlib.Path(tempfile.gettempdir()) / 'crosshatch-integration-server.log'
    with log_path.open('w') as log:
        server = subprocess.Popen([str(node), '--import', str(binding), str(resources / 'main.js'),
                                   f'--config-dir={directory / "config"}', '--admin-address=127.0.0.1',
                                   '--admin-port=18000', '--disable-admin-password', '--log-level=warn'],
                                  stdout=log, stderr=subprocess.STDOUT)
        try:
            deadline = time.monotonic() + 20
            while time.monotonic() < deadline:
                if server.poll() is not None:
                    raise RuntimeError(f'Companion exited; see {log_path}')
                try:
                    with socket.create_connection(('127.0.0.1', 18000), timeout=.2):
                        break
                except OSError:
                    time.sleep(.1)
            else:
                raise RuntimeError(f'Companion did not start; see {log_path}')
            subprocess.run([str(node), str(root / 'test/companion/integration.mjs')],
                           cwd=root, check=True, timeout=60)
        finally:
            server.terminate()
            try:
                server.wait(timeout=10)
            except subprocess.TimeoutExpired:
                server.kill()
                server.wait()
