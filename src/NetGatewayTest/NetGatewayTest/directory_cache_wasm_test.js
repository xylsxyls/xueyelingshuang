'use strict';

// Real native nodes.cache -> test-only Wasm bindings -> actual C++ cache parser.
// Independent malformed and roundtrip expectations belong to this test project.
const fs = require('fs');
const path = require('path');
const assert = require('assert').strict;
const crypto = require('crypto');
const { start } = require('./NetTestProcessHost');
const Deadline = require('./NetTestDeadline');
const { NetInterfaceRuntime } = require('./NetInterfaceRuntime');
const { NetInterfaceDirectory } = require('./NetInterfaceDirectory');

async function main() {
    const options = {};
    for (const value of process.argv.slice(2)) {
        const split = value.indexOf('=');
        const name = value.slice(0, split);
        assert.ok(split > 0 && ['--module', '--cache', '--server', '--output'].includes(name) && !options[name]);
        options[name] = value.slice(split + 1);
    }
    for (const name of ['--module', '--output']) assert.ok(options[name], 'Missing ' + name);
    assert.ok(!!options['--cache'] !== !!options['--server'], 'Choose --cache or --server');
    assert.ok(!fs.existsSync(options['--output']), 'Use a fresh report');
    const modulePath = path.resolve(options['--module']);
    if (options['--server']) {
        const fixture = path.resolve(options['--output'] + '.fixture');
        const output = path.resolve(options['--output'] + '.host');
        fs.mkdirSync(output);
        const child = start(process.execPath, [path.join(__dirname, 'mesh_gateway_process_test.js'),
            '--server=' + path.resolve(options['--server']), '--module=' + modulePath, '--output=' + fixture],
            'mesh', output, /Authenticated two-node mesh/);
        const deadline = new Deadline(75000, 'Native directory cache fixture');
        try {
            const result = await deadline.wait(child.completed);
            fs.writeFileSync(options['--output'] + '.fixture.log', result.stdout + result.stderr);
            assert.equal(result.code, 0, 'Native cache fixture failed');
            assert.ok(!result.signal, 'Native cache fixture was terminated');
        } finally {
            deadline.close();
            child.cancel();
            await child.completed;
        }
        options['--cache'] = path.join(fixture, 'nodes-live.cache');
    }
    const runtime = await NetInterfaceRuntime.load(require(modulePath), {
        randomSource: length => Promise.resolve(Uint8Array.from(crypto.randomBytes(length))),
        moduleOptions: { noInitialRun: true, wasmBinary: require('./read_wasm').readWasm(modulePath) }
    });
    const cache = Uint8Array.from(fs.readFileSync(options['--cache']));
    const directory = new NetInterfaceDirectory(runtime, cache, true);
    let exported;
    let original;
    try {
        original = directory.points();
        assert.ok(original.length >= 2);
        assert.ok(original.every(point => point.port > 0 && point.boot.length === 2 && point.boot.some(value => value !== 0)));
        exported = directory.cache();
    } finally { directory.dispose(); }
    const roundtrip = new NetInterfaceDirectory(runtime, exported, true);
    try { assert.deepEqual(roundtrip.points(), original); } finally { roundtrip.dispose(); }
    const malformed = exported.slice();
    malformed[malformed.length - 1] ^= 1;
    assert.throws(() => new NetInterfaceDirectory(runtime, malformed, true), error => error.code === -2); // NI_PROTOCOL_ERROR
    assert.throws(() => new NetInterfaceDirectory(runtime, exported.subarray(0, 47), true));
    // Extract an independent fixed cache envelope's raw protobuf to verify both C ABI parsers agree.
    const raw = cache.slice(16, cache.length - 32);
    const discovery = new NetInterfaceDirectory(runtime, raw);
    try { assert.deepEqual(discovery.points(), original); } finally { discovery.dispose(); }
    const result = { pass: true, nodes: original.length, nativeCacheParsedByWasm: true,
        fixedWidthBootPreserved: true, cacheRoundtrip: true, corruptedAndTruncatedRejected: true };
    fs.writeFileSync(options['--output'], JSON.stringify(result, null, 2));
    console.log('Native directory cache and test-only Wasm binding interoperability: PASS');
}

process.exitCode = 125; main().then(() => { if (process.exitCode === 125) process.exitCode = 0; }).catch(error => { console.error(error.stack || String(error)); process.exitCode = 1; });