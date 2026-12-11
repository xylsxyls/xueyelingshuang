"""Package staged modules in WeChat's native .wasm.br format using the SDK's Node."""
import ast
import os
from pathlib import Path
import subprocess
import sys


def pack(emsdk, modules):
    env = dict(os.environ, EMSDK=str(emsdk), EM_CONFIG=str(emsdk / '.emscripten'))
    query = [sys.executable, emsdk / 'upstream/emscripten/em-config.py', 'NODE_JS']
    node = ast.literal_eval(subprocess.check_output(query, env=env, text=True).strip())
    script = """
const fs = require('fs');
const zlib = require('zlib');
for (const file of process.argv.slice(1)) {
    const source = fs.readFileSync(file);
    const compressed = zlib.brotliCompressSync(source, {
        params: { [zlib.constants.BROTLI_PARAM_QUALITY]: 10 }
    });
    if (!zlib.brotliDecompressSync(compressed).equals(source)) {
        throw new Error('Wasm compression verification failed: ' + file);
    }
    fs.writeFileSync(file + '.br', compressed);
    fs.unlinkSync(file);
}
"""
    subprocess.run([*node, '-e', script, *modules], env=env, check=True)


if __name__ == '__main__':
    pack(Path(sys.argv[1]), sys.argv[2:])
