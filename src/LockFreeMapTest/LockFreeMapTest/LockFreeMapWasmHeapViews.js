'use strict';

// 仅用于隔离诊断：刷新旧工具链遗漏的 64 位堆视图，不改原始产物或编译器安装。
const fs = require('node:fs');
const path = require('node:path');
const crypto = require('node:crypto');

const {ScriptNodes, CheckBindings, ApplyChanges} = require('./LockFreeMapWasmSyntax');

/** 只替换直接使用 HEAP64 或 HEAPU64 的下标表达式，返回新脚本及替换数。
 * 适用范围为使用全局 wasmMemory 和 updateMemoryViews 的普通胶水脚本。
 */
function RefreshViews(original) {
    const nodes = ScriptNodes(original);
    if (original.includes('LockFreeMapTestHeap')) { throw new Error('重复安装堆视图诊断'); }
    CheckBindings(nodes, new Set(['HEAP64', 'HEAPU64', 'wasmMemory', 'updateMemoryViews']),
        new Set(['LockFreeMapTestHeapI64', 'LockFreeMapTestHeapU64']), new Set(['updateMemoryViews']));
    const edits = [];
    for (const node of nodes) {
        if (node.type === 'MemberExpression' && node.computed && node.object.type === 'Identifier' &&
            (node.object.name === 'HEAP64' || node.object.name === 'HEAPU64')) {
            const {start, end, name} = node.object;
            edits.push({start, end, text: name === 'HEAP64' ? 'LockFreeMapTestHeapI64()' : 'LockFreeMapTestHeapU64()'});
        }
    }
    if (!edits.length) { throw new Error('no direct 64-bit heap access found'); }
    const helpers = '\nfunction LockFreeMapTestHeapI64(){if(wasmMemory.buffer!==HEAP64.buffer){updateMemoryViews();}return HEAP64;}\n' +
        'function LockFreeMapTestHeapU64(){if(wasmMemory.buffer!==HEAPU64.buffer){updateMemoryViews();}return HEAPU64;}\n';
    edits.push({start: original.length, end: original.length, text: helpers});
    return {result: ApplyChanges(original, edits), replacements: edits.length - 1};
}

/** 仅运行内置样例。扩大缓冲区后，带符号和无符号的访问必须同时更新。 */
function TestViews() {
    const fixture = 'const wasmMemory={buffer:new ArrayBuffer(8)};let HEAP64, HEAPU64;' +
        'function updateMemoryViews(){HEAP64=new BigInt64Array(wasmMemory.buffer);HEAPU64=new BigUint64Array(wasmMemory.buffer);}' +
        'updateMemoryViews();wasmMemory.buffer=new ArrayBuffer(16); /*HEAP64[0]*/' +
        'const label="HEAPU64[0]", obj={HEAP64:[1]};HEAP64[1]=-1n;globalThis.valid=obj.HEAP64[0]===1&&HEAPU64[1]===18446744073709551615n;' +
        'wasmMemory.buffer=new ArrayBuffer(24);HEAPU64[2]=18446744073709551615n;globalThis.valid=globalThis.valid&&HEAP64[2]===-1n;';
    const {result, replacements} = RefreshViews(fixture);
    const context = {};
    require('node:vm').runInNewContext(result, context);
    if (!context.valid || replacements !== 4) { throw new Error('堆视图验证失败'); }
    for (const invalid of [result, fixture + 'function f(HEAP64){return HEAP64[0]}',
        fixture + '{const HEAPU64=[];}', fixture + 'function f({a:HEAP64}){}',
        fixture + 'updateMemoryViews = () => {};', fixture.replace('const wasmMemory=', 'const other=')]) {
        try { RefreshViews(invalid); } catch (error) { continue; }
        throw new Error('未拒绝遮蔽、缺少声明或重复替换');
    }
}

/** 将诊断脚本及摘要输出到输入文件旁，禁止覆盖已有文件。 */
function WriteViews() {
    if (process.argv.length !== 4) {
        throw new Error('expected input.js output.js');
    }
    const input = path.resolve(process.argv[2]);
    const output = path.resolve(process.argv[3]);
    if (input === output || path.dirname(input) !== path.dirname(output) ||
        fs.existsSync(output) || fs.existsSync(output + '.json')) {
        throw new Error('output must be a new sibling file');
    }
    const original = fs.readFileSync(input, 'utf8');
    const {result, replacements} = RefreshViews(original);
    fs.writeFileSync(output, result, {flag: 'wx'});
    const digest = value => crypto.createHash('sha256').update(value).digest('hex');
    fs.writeFileSync(output + '.json', JSON.stringify({input, output, replacements,
        input_sha256: digest(original), output_sha256: digest(result), diagnostic_only: true}, null, 2), {flag: 'wx'});
}
try {
    if (process.argv.length === 3 && process.argv[2] === '--selftest-views') {
        TestViews();
    } else {
        WriteViews();
    }
} catch (error) {
    process.stderr.write(String(error) + '\n');
    process.exitCode = 1;
}