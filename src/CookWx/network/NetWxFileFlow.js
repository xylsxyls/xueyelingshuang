'use strict';

// The complete protocol/file binding belongs to the selected NetPeer module.
class NetWxFileFlow {
    constructor(client, metadata, product, sender, io) {
        const connection = typeof client.connection === 'function' ? client.connection() : client;
        if (!connection || !connection.runtime || typeof connection.runtime.module.NetFileTransfer !== 'function')
            throw new Error('The complete NetPeer file binding is required');
        return new connection.runtime.module.NetFileTransfer(connection, metadata, product, sender, io);
    }
}
module.exports = { NetWxFileFlow };