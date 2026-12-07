'use strict';
const { setModuleBits } = require('./WasmMemory');

// Account and NetPeer have separate Wasm heaps. Only bounded ABI arguments
// cross this bridge; protobuf and account rules remain in their respective C++ modules.
async function loadAccountRuntime(factory, networkRuntime, moduleOptions = {}) {
    const network = networkRuntime.module;
    const accountBits = factory.sdk ? factory.sdk.bits : 32;
    if (accountBits !== (network.wasmBits || 32)) throw new Error('Account and NetPeer ABI targets differ');
    const module = setModuleBits(await factory(moduleOptions), factory);
    if (module.HEAPU8.buffer === network.HEAPU8.buffer || typeof module._accountClientBuildRequest !== 'function')
        throw new Error('Expected the independent Account SDK');
    return { module, networkRuntime };
}

async function loadWxModule(factory, wasmPath) {
    if (typeof WXWebAssembly === 'undefined') throw new Error('当前微信版本不支持账号模块');
    let timer;
    let rejectLoad;
    const failed = new Promise((resolve, reject) => {
        rejectLoad = reject;
        timer = setTimeout(() => reject(new Error('账号模块加载超时')), 10000);
    });
    try {
        return await Promise.race([failed, factory({
            wasmApi: WXWebAssembly,
            instantiateWasm(imports, receive) {
                WXWebAssembly.instantiate(wasmPath, imports).then(result => receive(result.instance, result.module)).catch(rejectLoad);
                return {};
            },
            onAbort: reason => rejectLoad(new Error(String(reason)))
        })]);
    } finally { clearTimeout(timer); }
}

function loadWxAccountRuntime(factory, wasmPath, networkRuntime) {
    return loadAccountRuntime(Object.assign(() => loadWxModule(factory, wasmPath), { sdk: factory.sdk }), networkRuntime);
}

module.exports = { loadAccountRuntime, loadWxAccountRuntime, loadWxModule };