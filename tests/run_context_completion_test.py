"""Launch the GUI test with a local deterministic clangd fixture on PATH."""
import os
import pathlib
import subprocess
import sys
import tempfile

fixture = pathlib.Path(__file__).with_name('context_completion_server.py')
with tempfile.TemporaryDirectory(prefix='ase-context-test-') as directory:
    fake = pathlib.Path(directory) / 'clangd'
    fake.write_bytes(fixture.read_bytes())
    fake.chmod(0o755)
    env = os.environ.copy()
    env['PATH'] = directory + os.pathsep + env.get('PATH', '')
    mode = sys.argv[2] if len(sys.argv) > 2 else 'token-context'
    if mode == 'incomplete':
        env['ASE_TEST_INCOMPLETE'] = '1'
        mode = 'default'
    elif mode in ('ranking', 'ranking-manual'):
        env['ASE_TEST_RANKING'] = '1'
    elif mode == 'variadic-parameters':
        env['ASE_TEST_VARIADIC'] = '1'
    sys.exit(subprocess.call([sys.argv[1], mode], env=env))
