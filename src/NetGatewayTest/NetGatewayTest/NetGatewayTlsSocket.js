'use strict';
const net = require('node:net');
const { Duplex } = require('node:stream');

// Independent Node TLS endpoint carried by the current NTW3 management records.
// The 24-byte envelope is checked independently, including its big-endian lengths.
class NetGatewayTlsSocket extends Duplex {
    constructor(port) {
        super();
        this.pending = Buffer.alloc(0);
        this.hello = false;
        this.socket = net.createConnection({ host: '127.0.0.1', port });
        this.socket.on('error', error => this.destroy(error));
        this.socket.on('data', bytes => {
            if (this.pending.length + bytes.length > 262144) {
                this.destroy(new Error('Independent TLS envelope queue exceeded its bound'));
                return;
            }
            this.pending = Buffer.concat([this.pending, bytes]);
            this.decode();
        });
        this.socket.on('end', () => {
            if (this.pending.length) this.destroy(new Error('Truncated NTW3 management record'));
            else this.push(null);
        });
        this.socket.on('close', () => { if (!this.destroyed) this.destroy(); });
        this.socket.write(NetGatewayTlsSocket.envelope(1, Buffer.alloc(0)));
    }

    static envelope(kind, bytes) {
        const header = Buffer.alloc(24);
        header.write('NTW3', 0, 'ascii');
        header[4] = 3;
        header[5] = kind;
        header.writeUInt32BE(bytes.length, 20);
        return Buffer.concat([header, bytes]);
    }

    decode() {
        try {
            while (this.pending.length >= 24) {
                const bytes = this.pending;
                const kind = bytes[5];
                const size = bytes.readUInt32BE(20);
                if (bytes.toString('ascii', 0, 4) !== 'NTW3' || bytes[4] !== 3 ||
                    bytes.subarray(6, 20).some(value => value !== 0) ||
                    size > 16384 || (kind === 1 ? this.hello || size !== 0 : kind !== 2 || !this.hello || size === 0)) {
                    throw new Error('Invalid independent NTW3 management envelope');
                }
                if (bytes.length < 24 + size) return;
                this.pending = bytes.subarray(24 + size);
                if (kind === 1) this.hello = true;
                else if (!this.push(bytes.subarray(24, 24 + size))) {
                    this.socket.pause();
                    return;
                }
            }
        } catch (error) { this.destroy(error); }
    }

    _read() {
        if (!this.socket) return;
        this.decode();
        if (!this.destroyed && this.readableLength < this.readableHighWaterMark) this.socket.resume();
    }

    _write(bytes, encoding, callback) {
        const frames = [];
        for (let offset = 0; offset < bytes.length; offset += 16384) {
            frames.push(NetGatewayTlsSocket.envelope(2, bytes.subarray(offset, offset + 16384)));
        }
        this.socket.write(Buffer.concat(frames), callback);
    }

    _final(callback) { this.socket.end(callback); }

    _destroy(error, callback) {
        if (this.socket) this.socket.destroy();
        callback(error);
    }
}

module.exports = { NetGatewayTlsSocket };