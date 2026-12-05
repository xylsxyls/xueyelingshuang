'use strict';

// Independent Node test fixture, not shipped with CookWx. OpenSSL owns TLS;
// the test peer implements the wire format independently of the product codec.
const crypto = require('node:crypto');

// Control and RPC frames carry complete metadata. A partial frame stays in the input buffer.
function readFrame(bytes) {
    if (!bytes.length) return null;
    if (bytes[0] !== 0xe3) throw new Error('Expected full compact header');
    if (bytes.length < 2) return null;
    const fields = [];
    let offset = 2;
    for (let field = 0; field < 3; ++field) {
        let value = 0;
        for (let shift = 0; ; shift += 7) {
            if (offset === bytes.length) return null;
            const byte = bytes[offset++];
            if ((shift === 28 && byte > 15) || (shift && byte === 0)) throw new Error('Invalid compact integer');
            value += (byte & 127) * 2 ** shift;
            if (byte < 128) break;
        }
        fields.push(value);
    }
    const [product, type, size] = fields;
    if (size > 1048576) throw new Error('Frame too large');
    const end = offset + 8 + size;
    if (bytes.length < end) return null;
    return { kind: bytes[1], product, type, id: bytes.readBigUInt64BE(offset), body: bytes.subarray(offset + 8, end), end };
}

function fullFrame(kind, product, type, id, body) {
    const header = [0xe3, kind];
    for (let value of [product, type, body.length]) {
        while (value >= 128) { header.push((value & 127) | 128); value >>>= 7; }
        header.push(value);
    }
    const request = Buffer.alloc(8);
    request.writeBigUInt64BE(id);
    return Buffer.concat([Buffer.from(header), request, body]);
}

function attachApplicationEcho(socket, options = {}) {
    let pending = Buffer.alloc(0);
    let ready = false;
    let rpcPending = Buffer.alloc(0);
    const rpcCancelled = new Set();
    const mode = options.mode || 'normal';
    socket.on('data', bytes => {
        if (ready) {
            if (options.onApplicationBytes) options.onApplicationBytes(bytes.length);
            if (mode === 'heartbeat') {
                rpcPending = Buffer.concat([rpcPending, bytes]);
                const expected = fullFrame(8, 0, 0, 0xfedcba9876543210n, Buffer.alloc(0));
                if (rpcPending.length < expected.length) return;
                if (!expected.equals(rpcPending)) return socket.destroy(new Error('Invalid PONG'));
                if (options.onPong) options.onPong();
                return;
            }
            if (mode === 'rpc') {
                rpcPending = Buffer.concat([rpcPending, bytes]);
                while (rpcPending.length) {
                    let frame;
                    try { frame = readFrame(rpcPending); } catch (error) { return socket.destroy(error); }
                    if (!frame) break;
                    rpcPending = rpcPending.subarray(frame.end);
                    const { kind, type, product, body } = frame;
                    const id = frame.id.toString();
                    if (kind === 6) { rpcCancelled.add(id); continue; }
                    if (kind !== 3 || body.length < 16 || body.toString('ascii', 0, 4) !== 'NRP2' ||
                        body.readUInt32BE(4) < 1 || body.readUInt32BE(4) > 60000 ||
                        body.readBigUInt64BE(8) !== 0n) return socket.destroy(new Error('Invalid RPC request'));
                    if (options.onRpc) options.onRpc({ id, type, cancelled: rpcCancelled.has(id) });
                    const replyBody = Buffer.from(type === 902 ? body.subarray(0, 16) : body);
                    replyBody.writeUInt32BE(type === 902 ? 1 : 0, 4);
                    const response = fullFrame(4, product, type === 903 ? 904 : type, frame.id, replyBody);
                    if (type === 901) setTimeout(() => { if (!socket.destroyed) socket.write(response); }, 120);
                    else {
                        if (!socket.write(response)) socket.pause();
                        if (type === 905) socket.write(response); // Deliberate duplicate completion.
                    }
                }
                return;
            }
            if (!socket.write(bytes)) socket.pause();
            return;
        }
        if (mode === 'silent') return;
        if (pending.length + bytes.length > 77) return socket.destroy(new Error('Business bytes before HELLO_REPLY'));
        pending = Buffer.concat([pending, bytes]);
        let hello;
        try { hello = readFrame(pending); } catch (error) { return socket.destroy(error); }
        if (!hello && pending.length < 77) return;
        if (!hello || hello.kind !== 1 || hello.product !== 0 || hello.type !== 2 || hello.id !== 0n ||
            hello.end !== pending.length || hello.body.length !== 64) return socket.destroy(new Error('Invalid compact HELLO'));
        const body = hello.body;
        if (body.toString('ascii', 0, 4) !== 'NHA2' || body.readUInt32BE(4) !== 2 ||
            !(body.readUInt32BE(8) & 1) || body.readUInt32BE(8) > 31 ||
            body.readUInt32BE(12) < 1 || body.readUInt32BE(12) > 3 ||
            body.readUInt32BE(16) < 1 || body.readUInt32BE(16) > 128 ||
            body.readUInt32BE(20) < 1024 || body.readUInt32BE(20) > 65536 ||
            body.readBigUInt64BE(56) !== 0n || !body.subarray(24, 40).some(byte => byte) ||
            !body.subarray(40, 56).some(byte => byte)) {
            return socket.destroy(new Error('Invalid application HELLO'));
        }
        if (options.onHello) options.onHello({ platform: body.readUInt32BE(12), device: body.subarray(40, 56).toString('hex') });
        const replyBody = Buffer.from(body);
        replyBody.write('NHR2', 0, 'ascii');
        replyBody.writeUInt32BE(body.readUInt32BE(8) & 3, 8);
        replyBody.writeUInt32BE(Math.min(body.readUInt32BE(16), 16), 16);
        replyBody.writeUInt32BE(Math.min(body.readUInt32BE(20), 4096), 20);
        crypto.randomFillSync(replyBody.subarray(40, 56));
        if (mode === 'wrong-nonce') replyBody[24] ^= 1;
        const reply = fullFrame(mode === 'early-business' ? 5 : 2, 0, 2, 0n, replyBody);
        ready = true;
        pending = Buffer.alloc(0);
        if (!socket.write(reply)) socket.pause();
        if (mode === 'heartbeat') {
            const ping = fullFrame(7, 0, 0, 0xfedcba9876543210n, Buffer.alloc(0));
            socket.write(ping);
        }
    });
    socket.on('drain', () => socket.resume());
}

module.exports = { attachApplicationEcho };