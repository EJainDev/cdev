"""Test the adapter boundary with local stubs, without invoking cdev."""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent
STUB = '''#!/usr/bin/env python3
import json, sys, subprocess
from pathlib import Path
request = json.loads(Path(sys.argv[1]).read_text())
source = Path(request["source"])
build = Path(request["build"])
'''


class Boundary(unittest.TestCase):
    def invoke(self, case, code, expected, message):
        with tempfile.TemporaryDirectory() as folder:
            stub = Path(folder)/'stub'
            stub.write_text(STUB + code)
            stub.chmod(0o755)
            p = subprocess.run([sys.executable, ROOT/'run.py', 'compare',
                                '--adapter', stub, '--case', case],
                               capture_output=True, text=True)
            self.assertEqual(p.returncode, expected, p.stdout+p.stderr)
            self.assertIn(message, p.stdout+p.stderr)

    def test_rollback(self):
        reject = 'print("unsupported evaluation", file=sys.stderr)\nsys.exit(42)'
        self.invoke('reject', reject, 0, 'rollback')
        for change in ['(source/".local").unlink()', '(source/"main.c").write_text("changed")',
                       '(source/"local-tool").chmod(0o600)', '(source/"empty").rmdir()',
                       '(source/"link").unlink()', '(source/"new").touch()']:
            self.invoke('reject', change+'\n'+reject, 1, 'differing fields')
        self.invoke('reject', 'build.mkdir()\n'+reject, 1, 'left build')
        self.invoke('reject', 'sys.exit(1)', 1, 'explicit rejection')
        self.invoke('reject', 'sys.exit(0)', 1, 'explicit rejection')

    def test_output(self):
        build_io = '''build.mkdir()
subprocess.run(["cc",source/"main.c","-o",build/"greet"], check=True)
Path("tests.json").write_text("[]")
'''
        self.invoke('io', build_io, 0, 'OK compare io')
        for before, after, field in [('hello','Hello','stdout'), ('missing','Missing','stderr'),
                                     ('return 7','return 8','status')]:
            mutation = f'p=source/"main.c"; p.write_text(p.read_text().replace({before!r},{after!r}))\n'
            self.invoke('io', mutation + build_io, 1, field)
        self.invoke('io', build_io+'Path("tests.json").write_text(\'["extra"]\')', 1, 'tests')


if __name__ == '__main__':
    unittest.main()
