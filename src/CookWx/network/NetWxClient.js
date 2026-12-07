'use strict';

// Application Promise compatibility only. NetPeer's NetSender owns TLS,
// heartbeat, requests, deadlines, credits, discovery and reconnects.
class NetWxConnection {
    constructor(client, generation) {
        this.client = client;
        this.generation = generation;
        this.runtime = client.runtime;
        this.options = client.options;
    }

    get ready() { return this.client.ready && this.client.sender.gatewayGeneration() === this.generation; }
    get disposed() { return this.client.disposed || !this.ready; }
    sendFrame(fields, bytes) {
        if (!this.ready) throw networkError(-7, undefined, 'The file connection generation has ended');
        return this.client.sendFrame(fields, bytes);
    }
    request(product, type, bytes, timeout) {
        if (!this.ready) throw networkError(-7, undefined, 'The file connection generation has ended');
        return this.client.request(product, type, bytes, timeout);
    }
    schedulePump() { if (this.ready) this.client.schedulePump(); }
    fail(error) { if (this.ready) this.client.fail(error); }
}

function networkError(code, status, message) {
    const error = new Error(message || ('Gateway operation failed: ' + code));
    error.code = code;
    if (status !== undefined) error.status = status;
    return error;
}

function words(value) { return [Number(value & 0xffffffffn), Number(value >> 32n)]; }

// Only upper Promise correlations and platform scheduling live in this object.
class NetWxClient {
    constructor(options) {
        if (!options || options.protocol !== 3 || !options.runtime || !options.runtime.module || !options.runtime.module.NetSender)
            throw networkError(-11, undefined, 'Use the complete NetPeer SDK and protocol 3');
        this.options = options;
        this.runtime = options.runtime;
        this.callbacks = new Map();
        this.events = [];
        this.disposed = false;
        this.recovering = false;
        this.released = false;
        this.pumping = false;
        this.timer = null;
        this.started = false;
        this.opening = null;
        this.connectPromise = this.resolveConnect = this.rejectConnect = null;
        this.pin = null;
        this.negotiated = null;
        this.lastError = null;
        this.closeReason = null;
        this.entry = this.runtime.module.NetSender.instance();
        this.sender = this.entry.createClient(this.runtime, {
            onSessionReady: (generation, maxRequests, maxChunk) => {
                this.events.push({ kind: 'ready', generation, maxRequests, maxChunk });
            },
            onSessionResult: (generation, requestId, product, type, status, bytes) => {
                const pending = this.callbacks.get(requestId);
                if (!pending || generation !== pending.generation) return;
                this.callbacks.delete(requestId);
                let error = pending.error || null;
                if (product !== pending.product || type !== pending.type) {
                    error = networkError(-4, undefined, 'Gateway result target does not match its request');
                    this.dispose(error);
                } else if (!error && !status && (this.disposed || generation !== this.sender.gatewayGeneration())) {
                    error = networkError(-7, undefined, 'The request connection generation has ended');
                }
                if (!error && status) error = networkError(status === 3 ? -9 : status === 4 ? -10 : -7, status);
                if (error) pending.reject(error);
                else pending.resolve(bytes);
            },
            onSessionFrame: (generation, frame) => {
                if (this.disposed || generation !== this.sender.gatewayGeneration()) return true;
                const id = words(frame.requestId);
                const received = { kind: frame.kind, product: frame.product, type: frame.type,
                    requestLow: id[0], requestHigh: id[1], payload: frame.bytes };
                return typeof this.options.onFrame !== 'function' || this.options.onFrame(received, this.connection()) !== false;
            },
            onSessionClosed: (generation, reason, detail) => {
                this.events.push({ kind: 'closed', generation, reason, detail });
            }
        });
    }

    get ready() { return !this.disposed && this.started && this.sender.gatewayReady(); }
    get deviceId() { return this.device; }

    connect() {
        if (this.disposed) return Promise.reject(this.closeReason || networkError(-7));
        if (this.ready) return Promise.resolve(this);
        if (this.connectPromise) return this.connectPromise;
        this.connectPromise = new Promise((resolve, reject) => { this.resolveConnect = resolve; this.rejectConnect = reject; });
        const pending = this.connectPromise;
        if (!this.opening && !this.started) {
            this.opening = this.open().catch(error => this.dispose(error)).finally(() => { this.opening = null; });
        }
        this.schedulePump();
        return pending;
    }

    async open() {
        const options = this.options;
        const device = typeof options.loadDevice === 'function' ? await options.loadDevice() : options.deviceId;
        if (this.disposed) return;
        if (!(device instanceof Uint8Array) || device.length !== 16 || !device.some(value => value !== 0))
            throw networkError(-1, undefined, 'A persistent device identity is required');
        this.device = device.slice();
        this.check(this.sender.prepareGateway());
        const points = [{ address: options.address || options.hostname, port: options.port }].concat(options.seeds || []);
        if (points.length > 64) throw networkError(-1, undefined, 'Too many gateway seeds');
        const seeds = points.map(point => {
            if (!point || typeof point.address !== 'string' || !Number.isInteger(point.port) || point.port < 1 || point.port > 65535)
                throw networkError(-1, undefined, 'Invalid gateway seed');
            return (point.address.indexOf(':') >= 0 ? '[' + point.address + ']' : point.address) + ':' + point.port;
        }).join(',');
        this.check(this.runtime.configureGateways(this.sender, seeds, ''));
        this.check(this.sender.configureCompression(options.compressionTypes || []));
        this.check(this.sender.connectServiceGateway(options.serviceId, { address: points[0].address, port: points[0].port,
            platform: options.platform, device: this.device, capabilities: options.capabilities === undefined ? 7 : options.capabilities,
            maxRequests: options.maxRequests === undefined ? 32 : options.maxRequests,
            maxChunk: options.maxChunk === undefined ? 65536 : options.maxChunk, timeoutMs: 5000 }));
        this.started = this.recovering = true;
        this.schedulePump();
    }

    check(result) {
        if (result !== 0) throw networkError(Number.isInteger(result) && result < 0 ? result : -4,
            undefined, 'Gateway operation was not accepted: ' + result);
        return result;
    }

    connection() {
        if (!this.ready) throw networkError(-7, undefined, 'Gateway is not ready');
        const generation = this.sender.gatewayGeneration();
        if (!this.pin || this.pin.generation !== generation) this.pin = new NetWxConnection(this, generation);
        return this.pin;
    }

    request(product, type, payload, timeout) { return this.requestWithBuilder(product, type, () => payload, timeout); }

    requestWithBuilder(product, type, builder, timeout = 10000) {
        if (typeof builder !== 'function') throw networkError(-1);
        return this.requestWithSubmitter(product, type, (sender, prepared) => {
            const admitted = sender.beginRequest(product, type, timeout);
            this.check(admitted.result);
            prepared(admitted.requestId);
            return sender.postRequest(admitted.requestId, builder(words(admitted.requestId)));
        });
    }

    // A dependent SDK may own reserve/build/post. Registration still precedes
    // every submission, and networking remains this selected NetSender's work.
    requestWithSubmitter(product, type, submitter) {
        if (!this.ready || typeof submitter !== 'function') throw networkError(-7);
        let requestId = 0n;
        let pending;
        let resolve;
        let reject;
        const promise = new Promise((yes, no) => { resolve = yes; reject = no; });
        const prepared = id => {
            if (typeof id !== 'bigint' || id === 0n || requestId !== 0n || this.callbacks.has(id)) throw networkError(-7);
            requestId = id;
            pending = { resolve, reject, error: null, product, type, generation: this.sender.gatewayGeneration() };
            this.callbacks.set(id, pending);
            promise.requestId = words(id);
        };
        promise.cancel = () => {
            if (this.callbacks.has(requestId) && !this.released) {
                this.sender.cancelRequest(requestId);
                this.schedulePump();
            }
        };
        try {
            this.check(submitter(this.sender, prepared));
        } catch (error) {
            if (!pending) throw error;
            this.callbacks.delete(requestId);
            this.sender.cancelRequest(requestId);
            reject(error);
        }
        if (!pending) throw networkError(-7);
        this.schedulePump();
        return promise;
    }

    sendFrame(fields, payload) {
        if (!this.ready || !Array.isArray(fields) || fields.length !== 5 || fields.some(value =>
            !Number.isInteger(value) || value < 0 || value > 0xffffffff)) throw networkError(-1);
        this.check(this.sender.postData({ kind: fields[0], product: fields[1],
            requestId: BigInt(fields[2]) + (BigInt(fields[3]) << 32n), type: fields[4], bytes: payload }));
        this.schedulePump();
    }

    schedulePump() {
        if (this.released || this.timer !== null) return;
        this.timer = setTimeout(() => { this.timer = null; this.pump(); }, 5);
    }

    flushEvents() {
        const events = this.events;
        this.events = [];
        for (const event of events) {
            if (event.kind === 'ready') {
                if (!this.ready || this.sender.gatewayGeneration() !== event.generation) continue;
                this.negotiated = { platform: this.options.platform, maxRequests: event.maxRequests, maxChunk: event.maxChunk };
                if (typeof this.options.onReady === 'function') this.options.onReady(this);
                if (!this.ready) continue;
                if (this.resolveConnect) this.resolveConnect(this);
                this.resolveConnect = this.rejectConnect = this.connectPromise = null;
            } else if (typeof this.options.onClose === 'function') {
                const error = this.closeReason || networkError(event.reason, undefined, 'Gateway connection ended: ' + event.reason);
                error.detail = event.detail;
                if (this.disposed && !this.closeReason) this.closeReason = error;
                this.options.onClose(error);
            }
        }
    }

    pump() {
        if (this.pumping || this.released) return;
        this.pumping = true;
        try {
            const state = this.entry.pollGateway(this.sender);
            if (state < 0) throw networkError(state);
            if (this.started && state === 0) this.disposed = true;
            this.recovering = this.started && !this.disposed && !this.ready;
            this.flushEvents();
            if (this.disposed && state === 0) {
                if (this.entry.destroyClient(this.sender) === 0) {
                    for (const pending of this.callbacks.values()) pending.reject(pending.error || this.closeReason || networkError(-7));
                    this.callbacks.clear();
                    this.released = true;
                    this.recovering = false;
                    this.flushEvents();
                    if (this.rejectConnect) this.rejectConnect(this.closeReason || networkError(-7));
                    this.resolveConnect = this.rejectConnect = this.connectPromise = null;
                }
            }
        } catch (error) {
            this.lastError = this.closeReason = error;
            this.disposed = true;
            this.recovering = false;
            this.sender.closeGateway(-7);
        } finally {
            this.pumping = false;
            if (!this.released && (this.started || this.disposed)) this.schedulePump();
        }
    }

    fail(error) { this.dispose(error); }

    dispose(reason) {
        if (this.released) return;
        this.disposed = true;
        this.recovering = false;
        this.closeReason = reason || this.closeReason || networkError(-10);
        for (const pending of this.callbacks.values()) pending.error = this.closeReason;
        this.sender.closeGateway(-10);
        this.schedulePump();
    }
}

async function loadWxDevice(runtime, wx, product) {
    if (!runtime.wxDevices) runtime.wxDevices = new Map();
    if (!runtime.wxDevices.has(product)) {
        const pending = Promise.resolve().then(async () => {
            const key = 'net.gateway.device.v3.' + product;
            let text = wx.getStorageSync(key);
            if (!text && product === 100) text = wx.getStorageSync('net.gateway.device.v2');
            if (typeof text === 'string' && /^[0-9a-f]{32}$/.test(text) && /[1-9a-f]/.test(text)) {
                wx.setStorageSync(key, text);
                return Uint8Array.from(text.match(/../g), value => parseInt(value, 16));
            }
            const value = await runtime.randomSource(16);
            const bytes = value instanceof Uint8Array ? value : new Uint8Array(value);
            if (bytes.length !== 16 || !bytes.some(byte => byte !== 0)) throw networkError(-7, undefined, 'Strong device identity unavailable');
            wx.setStorageSync(key, Array.from(bytes, byte => byte.toString(16).padStart(2, '0')).join(''));
            return bytes;
        }).catch(error => { runtime.wxDevices.delete(product); throw error; });
        runtime.wxDevices.set(product, pending);
    }
    return runtime.wxDevices.get(product);
}

function createServiceClient(options) { return new NetWxClient(options); }

function createWxClient(runtime, options, wx) {
    if (!wx || typeof wx.getPerformance !== 'function') throw networkError(-11);
    const clock = wx.getPerformance();
    return createServiceClient(Object.assign({}, options, { runtime, platform: 3,
        loadDevice: () => loadWxDevice(runtime, wx, options.serviceId), clock: () => clock.now() }));
}

async function loadWxRuntime(factory, wasmPath, wx) {
    if (typeof WXWebAssembly === 'undefined') throw networkError(-11, undefined, 'WXWebAssembly is required');
    let timer;
    let rejectLoad;
    const failed = new Promise((resolve, reject) => {
        rejectLoad = reject;
        timer = setTimeout(() => reject(networkError(-9, undefined, 'Network module loading timed out')), 10000);
    });
    try {
        const loading = factory({ wasmApi: WXWebAssembly, performance: wx.getPerformance(),
            instantiateWasm(imports, receive) {
                WXWebAssembly.instantiate(wasmPath, imports).then(result => receive(result.instance, result.module)).catch(rejectLoad);
                return {};
            }, onAbort: reason => rejectLoad(new Error(String(reason)))
        }).then(module => {
            if (typeof module.NetPeerRuntime !== 'function') throw new Error('The complete NetPeer binding is required');
            return module.NetPeerRuntime.create(module.NetPeerRuntime.wxOptions(wx));
        });
        return await Promise.race([failed, loading]);
    } finally { clearTimeout(timer); }
}

module.exports = { NetWxClient, loadWxRuntime, createWxClient, createServiceClient };