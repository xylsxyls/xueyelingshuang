'use strict';

// 仅对私有Wasm测试产物分别统计 JS 查表成功次数与 dynCall 尝试次数，不改容器或共享SDK
const fs = require('fs');
const path = require('path');
const vm = require('vm');
const {ScriptNodes, CheckBindings, ApplyChanges} = require('./LockFreeMapWasmSyntax');

/** 给生成的invoke包装加入诊断计数，保留原调用和异常处理
 * 参数依次为输入JS及不同路径的输出JS；未匹配包装时明确失败
 */
function InstrumentInvokes() {
    if (process.argv.length !== 4) {
        throw new Error('需要输入JS和输出JS两个路径');
    }
    const source = path.resolve(process.argv[2]);
    const destination = path.resolve(process.argv[3]);
    if (path.dirname(source) !== path.dirname(destination) || source === destination || fs.existsSync(destination) || fs.existsSync(destination + '.instrumentation.json')) {
        throw new Error('诊断输出必须使用同目录新路径，不能覆盖原始JS或已有产物');
    }
    const original = fs.readFileSync(source, 'utf8');
    const {marked, wrappers} = BuildInstrumentedSource(original);
    fs.writeFileSync(destination, marked, {encoding: 'utf8', flag: 'wx'});
    fs.writeFileSync(destination + '.instrumentation.json', JSON.stringify({source, destination, wrappers}, null, 2), {encoding: 'utf8', flag: 'wx'});
}

/** 对 Emscripten 的普通脚本保留原声明、参数及返回值
 * original 为未压缩函数名的胶水脚本，返回安装标记、计数逻辑和实际包装数
 */
function BuildInstrumentedSource(original) {
    if (original.includes('lockFreeMapInvokeWrappers')) {
        throw new Error('不允许重复安装诊断包装');
    }
    const nodes = ScriptNodes(original);
    const declarations = nodes.filter(node => node.type === 'FunctionDeclaration' &&
        node.id && /^invoke_[A-Za-z0-9_]+$/.test(node.id.name));
    // 胶水代码只接受顶层命名包装，避免局部同名函数改变安装时机和包装总数。
    const names = new Set(declarations.map(node => node.id.name));
    CheckBindings(nodes, names, new Set(['globalThis', 'Number']), new Set([...names, 'getWasmTableEntry']));
    // 语句列表中的独立调用可能依靠换行自动分号。改写后以左括号开头，必须保留分隔。
    const starts = new Set();
    for (const item of nodes) {
        const statements = item.type === 'BlockStatement' ? item.body : item.type === 'SwitchCase' ? item.consequent : [];
        for (const statement of statements) {
            if (statement.type === 'ExpressionStatement') { starts.add(statement.start); }
        }
    }
    const wrappers = declarations.length;
    if (wrappers === 0) {
        throw new Error('没有匹配invoke包装，不能把零计数当作测量结果');
    }
    const start = declarations[0].start;
    const edits = [{start, end: start, text: 'globalThis.lockFreeMapInvokeWrappers=' + wrappers + ';'}];
    for (const node of declarations) {
        const name = node.id.name;
        if (!node.params.length || node.params[0].name !== 'index' ||
            node.params.some(item => item.type !== 'Identifier') || node.async || node.generator) {
            throw new Error('重复或不支持的invoke声明 ' + name);
        }
        // 含 i64 的包装可能只转发到 Wasm 导出的 dynCall，JS 看不到查表结果。
        const bridge = 'dynCall_' + name.slice('invoke_'.length);
        const lookups = nodes.filter(item => item.start > node.body.start && item.end < node.body.end &&
            item.type === 'CallExpression' && (item.callee.name === 'getWasmTableEntry' ||
                (item.callee.type === 'Identifier' && item.callee.name.startsWith('dynCall_'))));
        if (lookups.length !== 1) {
            throw new Error('无法确定唯一的原始查表位置 ' + name);
        }
        const lookup = lookups[0];
        const nested = nodes.some(item => item.start > node.body.start && item.start < lookup.start &&
            item.end >= lookup.end && ['FunctionDeclaration', 'FunctionExpression', 'ArrowFunctionExpression'].includes(item.type));
        const forwarded = lookup.callee.name === bridge;
        if (forwarded ? lookup.arguments.length !== node.params.length ||
            lookup.arguments.some((arg, i) => arg.type !== 'Identifier' || arg.name !== node.params[i].name) :
            lookup.callee.name !== 'getWasmTableEntry' || lookup.arguments.length !== 1) {
            throw new Error('不支持的桥接签名或参数 ' + name);
        }
        const argument = lookup.arguments[0];
        const direct = argument && argument.type === 'Identifier' && argument.name === 'index';
        const numeric = argument && argument.type === 'CallExpression' && argument.callee.name === 'Number' &&
            argument.arguments.length === 1 && argument.arguments[0].name === 'index';
        // 仅放行查表表达式及首个形参中的指定标识符，拒绝同名绑定、重新赋值和动态作用域。
        const allowed = new Set([node.params[0], lookup.callee, argument]);
        if (numeric) {
            allowed.add(argument.callee);
            allowed.add(argument.arguments[0]);
        }
        const shadowed = nodes.some(item => item.start >= node.start && item.end <= node.end &&
            (item.type === 'WithStatement' || (item.type === 'Identifier' && !allowed.has(item) &&
                ['index', 'Number', bridge, 'getWasmTableEntry', 'globalThis', 'eval'].includes(item.name))));
        if (shadowed || nested || lookup.optional ||
            (!direct && (!numeric || argument.optional))) {
            throw new Error('不支持的查表作用域或参数 ' + name);
        }
        if (forwarded) {
            // 在原调用处透明传回第一个实参。绝不额外查表或改变转发函数和异常路径。
            const text = '((lfmSlot)=>{if(globalThis.lockFreeMapInvokeEnabled){try{' +
                'const lfmKey="' + name + ':"+lfmSlot;const lfmCounts=globalThis.lockFreeMapDynCallCounts;' +
                'lfmCounts[lfmKey]=(lfmCounts[lfmKey]||0)+1;' +
                '}catch(lfmError){globalThis.lockFreeMapInvokeFailed=true;}}return lfmSlot;})(index)';
            edits.push({start: argument.start, end: argument.end, text});
            continue;
        }
        // 原查表表达式在包装的 try 内只求值一次，查表异常沿原路径传播。
        const call = original.slice(lookup.start, lookup.end);
        const text = (starts.has(lookup.start) ? ';' : '') + '((lfmTarget)=>{if(globalThis.lockFreeMapInvokeEnabled){try{' +
            'const lfmKey="' + name + ':"+index+":"+lfmTarget.name;' +
            'const lfmCounts=globalThis.lockFreeMapInvokeCounts;' +
            'lfmCounts[lfmKey]=(lfmCounts[lfmKey]||0)+1;' +
            '}catch(lfmError){globalThis.lockFreeMapInvokeFailed=true;}}return lfmTarget;})(' + call + ')';
        edits.push({start: lookup.start, end: lookup.end, text});
    }
    return {marked: ApplyChanges(original, edits), wrappers};
}

/** 仅执行固定的内存样例，核对开关、异常传播、多个包装和返回值
 * 任何不一致抛出异常，由入口报告非零退出状态
 */
function TestInstrumentedSource() {
    const fixture = "'use strict';function getWasmTableEntry(index){return function add(n){return n+index;}}\n" +
        '/*function invoke_v(index){}*/const label="function invoke_v(index){}";\n' +
        'function invoke_ii(index,n){return getWasmTableEntry(index)(n);}\n' +
        'function invoke_v ( index ) {getWasmTableEntry(index);throw new Error("fixture");}\n' +
        'function invoke_iii(index,lfmTarget,lfmKey){getWasmTableEntry(Number(index));let lfmCounts=7;return lfmTarget+lfmKey+lfmCounts;}';
    const {marked, wrappers} = BuildInstrumentedSource(fixture);
    for (const invalid of [marked, '/*function invoke_i(index){}*/', 'function invoke_v(index){}',
        'function invoke_v(index){getWasmTableEntry(index);getWasmTableEntry(index);}',
        'function invoke_i(index){return getWasmTableEntry(index+1)();}',
        'function invoke_j(index){return dynCall_i(index);}',
        'function invoke_j(index){return dynCall_j(index+1);}',
        'function invoke_j(index){return dynCall_j?.(index);}',
        'function invoke_ij(index,l,h){return dynCall_ij(index,h,l);}',
        'function invoke_j(index){var dynCall_j;return dynCall_j(index);}',
        'function invoke_j(index){getWasmTableEntry(index);return dynCall_j(index);}',
        'function invoke_i(index){return (()=>getWasmTableEntry(index))()();}',
        'function invoke_i(index){function nested(){return getWasmTableEntry(index);}return nested()();}',
        'function local(){function invoke_i(index){getWasmTableEntry(index);}}',
        'function invoke_i(index){ {let index=2; getWasmTableEntry(index);} }',
        'function invoke_i(index){var getWasmTableEntry;getWasmTableEntry(index);}',
        'function invoke_i(index,Number){getWasmTableEntry(Number(index));}',
        'function invoke_i(index,globalThis){getWasmTableEntry(index);}',
        'function invoke_i(index){index++;getWasmTableEntry(index);}',
        'function invoke_i(index){getWasmTableEntry?.(index);}',
        'const globalThis={};' + fixture, 'const Number=String;' + fixture,
        'globalThis.Number = i => i + 1;' + fixture, 'globalThis["Number"] = String;' + fixture,
        'globalThis.globalThis = {};' + fixture,
        fixture + 'invoke_ii=function(){};', fixture + '({a:invoke_ii}={});',
        fixture + 'for(invoke_ii of []){}', fixture + 'globalThis.invoke_ii=0;',
        fixture + 'function invoke_v(index){getWasmTableEntry(index);}']) {
        try { BuildInstrumentedSource(invalid); } catch (error) { continue; }
        throw new Error('未拒绝无效或重复包装');
    }
    // 前一句没有分号，以及无块的条件分支。开关两态都须忠实保留顺序、返回值和异常。
    const boundary = 'function invoke_v(index){log()\ngetWasmTableEntry(index)();return 8;}' +
        'function invoke_i(index,run){if(run)getWasmTableEntry(index)();else return 4;}';
    const wrapped = BuildInstrumentedSource(boundary).marked;
    for (const enabled of [false, true]) {
        let trace = '';
        const environment = {
            lockFreeMapInvokeEnabled: enabled, lockFreeMapInvokeCounts: {},
            log() { trace += 'L'; },
            getWasmTableEntry(slot) {
                trace += 'G';
                return function visit() {
                    trace += 'V';
                    if (slot === 2) { throw new Error('boundary'); }
                };
            }
        };
        vm.runInNewContext(wrapped, environment);
        if (environment.invoke_v(1) !== 8 || environment.invoke_i(1, false) !== 4 || trace !== 'LGV') {
            throw new Error('包装改变了语句分隔或条件控制');
        }
        let message = '';
        try { environment.invoke_i(2, true); } catch (error) { message = error.message; }
        const counts = environment.lockFreeMapInvokeCounts;
        if (message !== 'boundary' || trace !== 'LGVGV' || Object.keys(counts).length !== (enabled ? 2 : 0) ||
            (enabled && (counts['invoke_v:1:visit'] !== 1 || counts['invoke_i:2:visit'] !== 1))) {
            throw new Error('诊断改写后顺序、异常或查表次数错误');
        }
    }
    // 一次直接查表、一次拆分 i64 的转发及一次转发异常，计数不得相互污染。
    const mixed = BuildInstrumentedSource('function invoke_ij(index,l,h){return dynCall_ij(index,l,h);}' +
        'function invoke_j(index){return dynCall_j(index);}' +
        'function invoke_i(index){return getWasmTableEntry(index)();}');
    for (const enabled of [false, true]) {
        const expected = new Error('dynCall');
        let calls = 0;
        const context = {
            lockFreeMapInvokeEnabled: enabled, lockFreeMapInvokeCounts: {}, lockFreeMapDynCallCounts: {},
            dynCall_ij(slot, l, h) { ++calls; return slot + l * 10 + h * 100; },
            dynCall_j(slot) { ++calls; if (slot === 9) { throw expected; } },
            getWasmTableEntry() { ++calls; return function read() { return 11; }; }
        };
        vm.runInNewContext(mixed.marked, context);
        let thrown;
        try { context.invoke_j(9); } catch (error) { thrown = error; }
        const attempts = context.lockFreeMapDynCallCounts;
        const success = context.lockFreeMapInvokeCounts;
        if (mixed.wrappers !== 3 || thrown !== expected || context.invoke_ij(1, 2, 3) !== 321 ||
            context.invoke_i(7) !== 11 || calls !== 3 || context.lockFreeMapInvokeFailed ||
            Object.keys(success).length !== (enabled ? 1 : 0) || Object.keys(attempts).length !== (enabled ? 2 : 0) ||
            (enabled && (attempts['invoke_j:9'] !== 1 || attempts['invoke_ij:1'] !== 1 || success['invoke_i:7:read'] !== 1))) {
            throw new Error('dynCall 计数或转发语义错误');
        }
    }
    const state = {lockFreeMapInvokeCounts: {}};
    vm.runInNewContext(marked, state);
    if (wrappers !== 3 || state.lockFreeMapInvokeWrappers !== 3 || state.invoke_ii(2, 5) !== 7 ||
        Object.keys(state.lockFreeMapInvokeCounts).length !== 0) {
        throw new Error('关闭计数时包装行为错误');
    }
    state.lockFreeMapInvokeEnabled = true;
    let thrown = false;
    try {
        state.invoke_v(1);
    } catch (error) {
        thrown = error.message === 'fixture';
    }
    if (!thrown || state.invoke_iii(4, 11, 13) !== 31 || state.lockFreeMapInvokeCounts['invoke_iii:4:add'] !== 1 ||
        state.invoke_ii(2, 3) !== 5 || state.lockFreeMapInvokeCounts['invoke_ii:2:add'] !== 1 ||
        state.lockFreeMapInvokeCounts['invoke_v:1:add'] !== 1) {
        throw new Error('开启计数后返回值、异常或计数错误');
    }
    // 同一个名称映射到模块函数 7，运行期表槽 2 与之无直接对应关系。
    const names = ParseFunctionNames(Buffer.from([0, 97, 115, 109, 1, 0, 0, 0,
        0, 13, 4, 110, 97, 109, 101, 1, 6, 1, 7, 3, 97, 100, 100]));
    if (names[7] !== 'add' || names[2] !== undefined || state.lockFreeMapInvokeCounts['invoke_ii:7:add']) {
        throw new Error('模块函数索引和运行期表槽混用');
    }
    // 只有原包装能发起查表，首个异常不可被诊断层吞掉，后续调用必须使用本次的函数。
    let lookups = 0;
    state.getWasmTableEntry = () => {
        const call = ++lookups;
        if (call === 1) { throw new Error('lookup'); }
        return function counted(n) { return call + n; };
    };
    let originalError = '';
    try { state.invoke_ii(5, 10); } catch (error) { originalError = error.message; }
    if (originalError !== 'lookup' || lookups !== 1 || state.invoke_ii(5, 10) !== 12 ||
        state.invoke_ii(5, 10) !== 13 || lookups !== 3 || state.lockFreeMapInvokeCounts['invoke_ii:5:counted'] !== 2) {
        throw new Error('包装改变了原查表次数、异常或返回值');
    }
    // 空表项和名称异常只让诊断失败，原包装仍然处理自己的返回或异常。
    for (const lookup of [() => null,
        () => ({get name() { throw new Error('name'); }})]) {
        state.getWasmTableEntry = lookup;
        state.lockFreeMapInvokeFailed = false;
        if (state.invoke_iii(4, 11, 13) !== 31 || !state.lockFreeMapInvokeFailed) {
            throw new Error('诊断失败改变了包装返回值');
        }
        state.lockFreeMapInvokeFailed = false;
        let message = '';
        try { state.invoke_v(1); } catch (error) { message = error.message; }
        if (message !== 'fixture' || !state.lockFreeMapInvokeFailed) {
            throw new Error('诊断失败改变了原异常');
        }
    }
}

/** 读取Wasm名称段中的模块函数索引，不能直接用运行期查表槽号查此映射
 * 输入为带profiling名称段的Wasm文件；输出为函数索引到名称的JSON映射
 */
function ReadFunctionNames(source, destination) {
    if (path.resolve(source) === path.resolve(destination) || fs.existsSync(destination)) {
        throw new Error('名称映射必须输出到新文件，不能覆盖输入Wasm或已有产物');
    }
    const names = ParseFunctionNames(fs.readFileSync(source));
    fs.writeFileSync(destination, JSON.stringify(names, null, 2), {encoding: 'utf8', flag: 'wx'});
}

/** 只校验自定义名称子段的编码、长度及重复索引，不验证模块主体或函数索引是否存在
 * bytes 是只读的输入 Buffer，返回索引到 UTF-8 名称的映射
 */
function ParseFunctionNames(bytes) {
    if (bytes.length < 8 || bytes.readUInt32LE(0) !== 0x6d736100 || bytes.readUInt32LE(4) !== 1) {
        throw new Error('输入不是Wasm模块');
    }
    const cursor = {position: 8, limit: bytes.length};
    // 读取至多32位的无符号LEB128，拒绝越界及无终止字节
    function ReadUnsigned() {
        let value = 0;
        for (let shift = 0; shift <= 28; shift += 7) {
            if (cursor.position >= cursor.limit) {
                throw new Error('名称段整数越界');
            }
            const byte = bytes[cursor.position++];
            if (shift === 28 && byte > 15) {
                throw new Error('名称段整数溢出');
            }
            value += (byte & 127) * Math.pow(2, shift);
            if ((byte & 128) === 0) {
                return value;
            }
        }
        throw new Error('名称段整数过长');
    }
    // UTF-8名字按编码字节数读取，不能越过当前子段边界
    function ReadName() {
        const length = ReadUnsigned();
        const end = cursor.position + length;
        if (end > cursor.limit) {
            throw new Error('函数名越界');
        }
        const name = bytes.toString('utf8', cursor.position, end);
        if (!Buffer.from(name, 'utf8').equals(bytes.subarray(cursor.position, end))) {
            throw new Error('名称不是有效UTF-8');
        }
        cursor.position = end;
        return name;
    }
    const result = {};
    while (cursor.position < bytes.length) {
        cursor.limit = bytes.length;
        const section = bytes[cursor.position++];
        const length = ReadUnsigned();
        const end = cursor.position + length;
        if (end > bytes.length) {
            throw new Error('Wasm段越界');
        }
        cursor.limit = end;
        if (section === 0 && ReadName() === 'name') {
            while (cursor.position < end) {
                cursor.limit = end;
                const subsection = bytes[cursor.position++];
                const size = ReadUnsigned();
                const subsectionEnd = cursor.position + size;
                if (subsectionEnd > end) {
                    throw new Error('Wasm名称子段越界');
                }
                cursor.limit = subsectionEnd;
                if (subsection === 1) {
                    const count = ReadUnsigned();
                    for (let index = 0; index < count; ++index) {
                        const functionIndex = ReadUnsigned();
                        if (Object.prototype.hasOwnProperty.call(result, functionIndex)) {
                            throw new Error('重复的函数索引');
                        }
                        result[functionIndex] = ReadName();
                    }
                    if (cursor.position !== subsectionEnd) {
                        throw new Error('函数名称子段字节数不符');
                    }
                }
                cursor.position = subsectionEnd;
            }
        }
        cursor.position = end;
    }
    if (Object.keys(result).length === 0) {
        throw new Error('模块没有函数名称段');
    }
    return result;
}

/** 用内存内的一个名称子段及其损坏变体检查诊断解析器
 * 只构造自定义段，不提供可执行函数。正常映射不符或接受损坏输入时抛异常
 */
function TestFunctionNames() {
    const header = [0, 97, 115, 109, 1, 0, 0, 0];
    // 将给定的名称映射正文包装成 name 自定义段。
    const fixture = data => Buffer.from(header.concat([0, 7 + data.length, 4, 110, 97, 109, 101, 1, data.length], data));
    const valid = fixture([1, 0, 1, 102]);
    if (ParseFunctionNames(valid)[0] !== 'f') {
        throw new Error('有效名称未解析');
    }
    const version = Buffer.from(valid);
    version[4] = 2;
    const invalid = [version, valid.subarray(0, valid.length - 1), Buffer.from(header),
        fixture([2, 0, 1, 102, 0, 1, 103]), fixture([1, 0, 1, 102, 0]),
        fixture([1, 0, 1, 255]), fixture([1, 128, 128, 128, 128, 16, 0])];
    for (const bytes of invalid) {
        try {
            ParseFunctionNames(bytes);
        } catch (error) {
            continue;
        }
        throw new Error('损坏的名称段未被拒绝');
    }
}
try {
    if (process.argv.length === 3 && process.argv[2] === '--selftest-names') {
        TestFunctionNames();
        TestInstrumentedSource();
    } else if (process.argv[2] === '--names' && process.argv.length === 5) {
        ReadFunctionNames(process.argv[3], process.argv[4]);
    } else {
        InstrumentInvokes();
    }
} catch (error) {
    process.stderr.write(String(error) + '\n');
    process.exitCode = 1;
}