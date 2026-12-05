#include "NetFacadeTestOwner.h"
#include "NetInterfaceTestAccess.h"
#include <atomic>
#include <memory>
#if defined(_WIN32) && defined(_DEBUG)
#include <crtdbg.h>
#include <malloc.h>
// 当前隔离审计线程；堆钩子不访问其他执行者的分配。
static std::atomic<uint32_t> s_fileAuditOwner(0);
#endif
uint32_t NetInterfaceFileAuditTest::m_checks = 0;

#define FILE_VERIFY(condition) { ++m_checks; if (!(condition)) { std::printf("FAIL %u %s\n", static_cast<uint32_t>(__LINE__), #condition); return false; } }

#if defined(_WIN32) && defined(_DEBUG)
int32_t NetInterfaceFileAuditTest::m_rejectAfter = -1;
uint32_t NetInterfaceFileAuditTest::m_allocations = 0;
uint32_t NetInterfaceFileAuditTest::m_exposed = 0;
uintptr_t NetInterfaceFileAuditTest::m_watchedAddress = 0;
uint32_t NetInterfaceFileAuditTest::m_watchedSize = 0;
uint32_t NetInterfaceFileAuditTest::m_observedFree = 0;

#endif

#include <LibuvTcp/LibuvTcpAPI.h>
#include "NetGatewayCrtHookScope.h"
#include "NetGatewayTestAccess.h"
#include "NetSenderTestAccess.h"
#include "NetTestTlsCertificates.h"
#include "CSystem/CSystemAPI.h"
#include "CStringManager/CStringManagerAPI.h"
#include "NetGatewaySuiteCases.h"
#include <stdexcept>
#include <cstdio>
#include <cstring>
#include <chrono>
#include <algorithm>
#include <cstdlib>
#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#endif

NetInterfaceFileInfo NetInterfaceFileAuditTest::info(uint64_t size, uint32_t chunk, uint32_t window, uint64_t resume)
{
    NetInterfaceFileInfo value = {};
    value.direction = 1; value.state = NI_FILE_TRANSFERRING; value.chunk = chunk; value.window = window;
    value.total = size; value.offset = resume; value.stream = UINT64_C(0xfedcba9876543210); value.expiresUtc = UINT64_C(4000000000);
    for (uint32_t index = 0; index < 32; ++index) { value.token[index] = static_cast<uint8_t>(index + 0x31); }
    value.transfer[0] = 0x17; value.scope[15] = 0x5b;
    return value;
}

NetInterfaceFrame NetInterfaceFileAuditTest::frame(const NetInterfaceFileInfo& info, uint16_t kind, const uint8_t* bytes, uint32_t size)
{
    NetInterfaceFrame value = {};
    value.m_kind = kind; value.m_productId = 7; value.m_requestId = info.stream;
    value.m_messageType = NI_FILE_DATA_TYPE; value.m_payload = bytes; value.m_payloadSize = size;
    return value;
}

bool NetInterfaceFileAuditTest::codec()
{
    NetInterfaceFileInfo original = info(2048,1024,2,1024);
    uint8_t wire[NET_INTERFACE_FILE_INFO_SIZE] = {};
    FILE_VERIFY(NetInterfaceFile::encodeInfo(original,wire,sizeof(wire)) == NI_OK);
    FILE_VERIFY(std::memcmp(wire,"NFI2",4)==0 && wire[7]==2 && wire[11]==1 && wire[15]==2 && wire[18]==4);
    FILE_VERIFY(wire[30]==8 && wire[38]==4 && wire[40]==0xfe && wire[47]==0x10 && wire[56]==0x17 && wire[151]==0x5b);
    NetInterfaceFileInfo parsed = {};
    FILE_VERIFY(NetInterfaceFile::parseInfo(wire,sizeof(wire),parsed)==NI_OK && parsed.total==2048 && parsed.offset==1024 && parsed.stream==original.stream);
    for(uint32_t size=0;size<160;++size)
    {
        std::memset(&parsed,0x77,sizeof(parsed));
        FILE_VERIFY(NetInterfaceFile::parseInfo(wire,size,parsed)==NI_PROTOCOL_ERROR && parsed.token[0]==0 && parsed.stream==0);
    }
    for(uint32_t index=152;index<160;++index)
    {
        wire[index]=1;
        FILE_VERIFY(NetInterfaceFile::parseInfo(wire,sizeof(wire),parsed)==NI_PROTOCOL_ERROR && parsed.total==0);
        wire[index]=0;
    }
    const uint8_t saved=wire[0];
    FILE_VERIFY(NetInterfaceFile::parseInfo(wire,sizeof(wire),*reinterpret_cast<NetInterfaceFileInfo*>(wire))==NI_INVALID_ARGUMENT && wire[0]==saved);
    uint64_t aligned[40]={};
    NetInterfaceFileInfo* inplace=reinterpret_cast<NetInterfaceFileInfo*>(aligned);
    *inplace=original;
    FILE_VERIFY(NetInterfaceFile::encodeInfo(*inplace,reinterpret_cast<uint8_t*>(aligned),sizeof(aligned))==NI_OK && std::memcmp(aligned,wire,sizeof(wire))==0);
    uint32_t fields[12]={}; uint8_t transfer[16]={}; uint8_t token[32]={}; uint8_t hash[32]={};
    FILE_VERIFY(NetInterface::fileInfoFields(wire,160,fields,transfer,token,hash)==NI_OK && fields[6]==1024 && fields[9]==0xfedcba98U);
    FILE_VERIFY(NetInterface::fileInfoFields(wire,160,fields,transfer,token,token)==NI_INVALID_ARGUMENT);
    FILE_VERIFY(NetInterface::fileInfoFields(wire,160,reinterpret_cast<uint32_t*>(wire),transfer,token,hash)==NI_INVALID_ARGUMENT && wire[0]==saved);
    std::vector<uint8_t> data(65536,0x5a); std::vector<uint8_t> encoded(65624,0x7f);
    for(uint32_t size=1;size<=65536;size=size==1?1024:size==1024?65536:65537)
    {
        NetInterfaceFileData value={};value.size=size;value.bytes=data.data();value.offset=UINT64_C(0x1fffffffffffffff)-size;
        std::memcpy(value.token,original.token,32);
        uint32_t required=0;
        FILE_VERIFY(NetInterfaceFile::encodeData(value,encoded.data(),static_cast<uint32_t>(encoded.size()),required)==NI_OK && required==size+88);
        NetInterfaceFileData result={}; NetInterfaceFrame input=frame(original,NI_DATA,encoded.data(),required);
        FILE_VERIFY(NetInterfaceFile::parseData(input,result)==NI_OK && result.bytes==encoded.data()+88 && result.size==size && result.offset==value.offset);
        FILE_VERIFY(std::memcmp(result.bytes,data.data(),size)==0);
        value.flags=1;
        FILE_VERIFY(NetInterfaceFile::encodeData(value,encoded.data(),static_cast<uint32_t>(encoded.size()),value.flags)==NI_INVALID_ARGUMENT && value.flags==1);
        value.flags=0;value.bytes=encoded.data();required=99;
        FILE_VERIFY(NetInterfaceFile::encodeData(value,encoded.data(),static_cast<uint32_t>(encoded.size()),required)==NI_INVALID_ARGUMENT && required==0);
        value.bytes=data.data();value.offset++;
        FILE_VERIFY(NetInterfaceFile::encodeData(value,encoded.data(),static_cast<uint32_t>(encoded.size()),required)==NI_INVALID_ARGUMENT && required==0);
        input.m_productId=0;
        FILE_VERIFY(NetInterfaceFile::parseData(input,result)==NI_PROTOCOL_ERROR && result.bytes==nullptr);
    }
    for(uint32_t operation=NI_FILE_OPEN_UPLOAD;operation<=NI_FILE_CANCEL;++operation)
    {
        NetInterfaceFileControl control={};control.operation=operation;control.transfer[0]=1;
        if(operation<=NI_FILE_OPEN_DOWNLOAD)
        {
            control.chunk=1024;control.window=2;control.key=data.data();control.keySize=512;
        }
        else{control.token[0]=1;}
        control.authorization=data.data();control.authorizationSize=2048;
        uint8_t output[2680]={};uint32_t required=0;
        FILE_VERIFY(NetInterfaceFile::encodeControl(control,output,sizeof(output),required)==NI_OK);
        NetInterfaceFileControl decoded={};
        FILE_VERIFY(NetInterfaceFile::parseControl(operation,output,required,decoded)==NI_OK && decoded.authorizationSize==2048 && decoded.operation==operation);
        FILE_VERIFY(NetInterfaceFile::encodeControl(control,output,sizeof(output),control.operation)==NI_INVALID_ARGUMENT && control.operation==operation);
        output[28]=1;
        FILE_VERIFY(NetInterfaceFile::parseControl(operation,output,required,decoded)==NI_PROTOCOL_ERROR && decoded.operation==0);
        control.authorizationSize=2049;
        FILE_VERIFY(NetInterfaceFile::encodeControl(control,output,sizeof(output),required)==NI_INVALID_ARGUMENT && required==0);
    }
    NetInterfaceFileAck ack={};ack.flags=2;ack.result=INT32_MIN;std::memcpy(ack.token,original.token,32);
    uint8_t ackBytes[88]={};
    FILE_VERIFY(NetInterfaceFile::encodeAck(ack,ackBytes,sizeof(ackBytes))==NI_OK);
    NetInterfaceFileAck decodedAck={};
    FILE_VERIFY(NetInterfaceFile::parseAck(frame(original,NI_DATA_ACK,ackBytes,88),decodedAck)==NI_OK && decodedAck.result==INT32_MIN);
    ack.flags=1;
    FILE_VERIFY(NetInterfaceFile::encodeAck(ack,ackBytes,sizeof(ackBytes))==NI_INVALID_ARGUMENT);
    NetInterfaceFileNotice notice={};notice.result=INT32_MIN;std::memcpy(notice.token,original.token,32);notice.transfer[0]=1;
    uint8_t noticeBytes[56]={};
    FILE_VERIFY(NetInterfaceFile::encodeNotice(notice,noticeBytes,sizeof(noticeBytes))==NI_OK);
    NetInterfaceFrame event=frame(original,NI_EVENT,noticeBytes,56);event.m_messageType=NI_FILE_CANCEL;
    NetInterfaceFileNotice decodedNotice={};
    FILE_VERIFY(NetInterfaceFile::parseNotice(event,decodedNotice)==NI_OK && decodedNotice.result==INT32_MIN);
    return true;
}

bool NetInterfaceFileAuditTest::transfer(uint32_t total,uint32_t chunk,uint32_t window,uint32_t batch,uint32_t resume)
{
    std::vector<uint8_t> source(total);std::vector<uint8_t> disk(total,0);
    for(uint32_t index=0;index<total;++index){source[index]=static_cast<uint8_t>(index*17+index/37);}
    if(resume){std::memcpy(disk.data(),source.data(),resume);}
    NetInterfaceFileInfo metadata=info(total,chunk,window,resume);
    FILE_VERIFY(NetInterface::sha256(total?source.data():nullptr,total,metadata.hash,32)==NI_OK);
    NetInterfaceFileFlow sender(metadata,7,true,1000),receiver(metadata,7,false,1000);
    FILE_VERIFY(receiver.setWriteBatchChunks(batch)==NI_OK);
    if(resume)
    {
        const uint32_t first=resume/2;
        if(first){FILE_VERIFY(sender.prime(0,source.data(),first)==NI_OK && receiver.prime(0,source.data(),first)==NI_OK);}
        FILE_VERIFY(sender.prime(first,source.data()+first,resume-first)==NI_OK && receiver.prime(first,source.data()+first,resume-first)==NI_OK);
    }
    uint64_t durable=resume;bool committed=false;uint32_t rounds=0;bool finished=false;
    for(;rounds<10000;++rounds)
    {
        FILE_VERIFY(sender.progress(1000+rounds)>=0 && receiver.progress(1000+rounds)>=0);
        uint64_t offset=0;uint32_t size=0;
        if(sender.readRequest(offset,size)==NI_READY)
        {
            FILE_VERIFY(offset+size<=source.size());
            FILE_VERIFY(sender.produced(offset,source.data()+static_cast<size_t>(offset),size)==NI_OK);
        }
        NetInterfaceFrame outgoing={};
        if(sender.peekOutput(outgoing)==NI_READY)
        {
            NetInterfaceFrame repeated={};
            FILE_VERIFY(sender.peekOutput(repeated)==NI_READY && repeated.m_payload==outgoing.m_payload && repeated.m_payloadSize==outgoing.m_payloadSize);
            const int32_t accepted=receiver.accept(outgoing);
            FILE_VERIFY(accepted==NI_OK || accepted==NI_LIMIT_EXCEEDED);
            if(accepted==NI_OK)
            {
                FILE_VERIFY(receiver.accept(outgoing)==NI_OK);
                FILE_VERIFY(sender.consumeOutput()==NI_OK);
            }
        }
        const uint8_t* bytes=nullptr;
        if(receiver.writeRequest(offset,bytes,size)==NI_READY)
        {
            FILE_VERIFY(offset==durable && offset+size<=total && std::memcmp(bytes,source.data()+static_cast<size_t>(offset),size)==0);
            FILE_VERIFY(receiver.written(offset+1,size,NI_OK)==NI_INVALID_STATE);
            std::memcpy(disk.data()+static_cast<size_t>(offset),bytes,size);durable+=size;
            FILE_VERIFY(receiver.written(offset,size,NI_OK)==NI_OK);
        }
        if(receiver.takeCommit()==NI_READY)
        {
            FILE_VERIFY(durable==total && disk==source && !committed);
            FILE_VERIFY(receiver.takeCommit()==NI_NEED_MORE);
            committed=true;
            FILE_VERIFY(receiver.committed(NI_OK)==NI_READY);
        }
        NetInterfaceFrame incoming={};
        if(receiver.peekOutput(incoming)==NI_READY)
        {
            NetInterfaceFileAck ack={};
            FILE_VERIFY(NetInterfaceFile::parseAck(incoming,ack)==NI_OK && ack.offset<=durable && (ack.flags!=1 || committed));
            FILE_VERIFY(sender.accept(incoming)==NI_OK);
            FILE_VERIFY(receiver.consumeOutput()==NI_OK);
        }
        if(sender.progress(1000+rounds)==NI_READY)
        {
            FILE_VERIFY(committed && receiver.progress(1000+rounds)==NI_READY && disk==source);
            sender.cancel();receiver.cancel();
            FILE_VERIFY(sender.progress(0)==NI_READY && receiver.progress(0)==NI_READY);
            finished=true;break;
        }
    }
    FILE_VERIFY(finished && rounds<10000);
    NetInterfaceFileInfo snapshot={};int32_t result=0;sender.snapshot(snapshot,result);
    FILE_VERIFY(snapshot.state==NI_FILE_COMPLETED && snapshot.stream==0 && snapshot.offset==total && result==NI_READY);
    return true;
}

bool NetInterfaceFileAuditTest::boundaries()
{
    NetInterfaceFileInfo metadata=info(0,1024,2,0);
    FILE_VERIFY(NetInterface::sha256(nullptr,0,metadata.hash,32)==NI_OK);
    NetInterfaceFileData end={};end.flags=1;std::memcpy(end.token,metadata.token,32);std::memcpy(end.hash,metadata.hash,32);
    uint8_t encoded[88]={};uint32_t required=0;
    FILE_VERIFY(NetInterfaceFile::encodeData(end,encoded,sizeof(encoded),required)==NI_OK);
    for(uint32_t taken=0;taken<2;++taken)
    {
        NetInterfaceFileFlow receiver(metadata,7,false,1000);
        FILE_VERIFY(receiver.accept(frame(metadata,NI_DATA,encoded,88))==NI_OK);
        if(taken){FILE_VERIFY(receiver.takeCommit()==NI_READY);}
        encoded[56]^=1;
        FILE_VERIFY(receiver.accept(frame(metadata,NI_DATA,encoded,88))==NI_PROTOCOL_ERROR);
        FILE_VERIFY(receiver.committed(NI_OK)==NI_PROTOCOL_ERROR && receiver.progress(1000)==NI_PROTOCOL_ERROR);
        encoded[56]^=1;
    }
    std::vector<uint8_t> contents(3072,0x5a),wire(1112);
    metadata=info(3072,1024,2,0);NetInterface::sha256(contents.data(),3072,metadata.hash,32);
    NetInterfaceFileData block={};block.bytes=contents.data();block.size=1024;std::memcpy(block.token,metadata.token,32);
    NetInterface::sha256(block.bytes,block.size,block.hash,32);
    NetInterfaceFile::encodeData(block,wire.data(),static_cast<uint32_t>(wire.size()),required);
    {
        NetInterfaceFileFlow receiver(metadata,7,false,1000);FILE_VERIFY(receiver.setWriteBatchChunks(2)==NI_OK);
        FILE_VERIFY(receiver.accept(frame(metadata,NI_DATA,wire.data(),required))==NI_OK);
        FILE_VERIFY(receiver.accept(frame(metadata,NI_DATA,wire.data(),required))==NI_OK);
        NetInterfaceFrame ack={};FILE_VERIFY(receiver.peekOutput(ack)==NI_NEED_MORE);
        block.offset=1024;NetInterfaceFile::encodeData(block,wire.data(),static_cast<uint32_t>(wire.size()),required);
        FILE_VERIFY(receiver.accept(frame(metadata,NI_DATA,wire.data(),required))==NI_OK);
        uint64_t offset=0;uint32_t size=0;const uint8_t* bytes=nullptr;
        FILE_VERIFY(receiver.writeRequest(offset,bytes,size)==NI_READY && size==2048);
        const uint8_t* borrowed=bytes;
        FILE_VERIFY(receiver.accept(frame(metadata,NI_DATA,wire.data(),required))==NI_OK && bytes==borrowed && bytes[1024]==0x5a);
        wire[88]^=1;NetInterface::sha256(wire.data()+88,1024,wire.data()+56,32);
        FILE_VERIFY(receiver.accept(frame(metadata,NI_DATA,wire.data(),required))==NI_PROTOCOL_ERROR);
        FILE_VERIFY(receiver.written(offset,size,NI_OK)==NI_PROTOCOL_ERROR);
    }
    {
        NetInterfaceFileFlow sender(metadata,7,true,1000,1000);
        FILE_VERIFY(sender.produced(0,contents.data(),1024)==NI_OK && sender.consumeOutput()==NI_OK);
        NetInterfaceFileAck ack={};std::memcpy(ack.token,metadata.token,32);uint8_t bytes[88]={};
        FILE_VERIFY(NetInterfaceFile::encodeAck(ack,bytes,88)==NI_OK);
        for(uint32_t now=1001;now<2000;now+=13)
        {
            FILE_VERIFY(sender.progress(now)==NI_OK && sender.accept(frame(metadata,NI_DATA_ACK,bytes,88))==NI_OK);
        }
        FILE_VERIFY(sender.progress(2000)==NI_TIMEOUT && sender.progress(1000)==NI_TIMEOUT);
    }
    {
        NetInterfaceFileFlow receiver(metadata,7,false,UINT64_MAX-1000,1000);
        FILE_VERIFY(receiver.progress(UINT64_MAX-1)==NI_OK && receiver.progress(UINT64_MAX)==NI_TIMEOUT);
    }
    return true;
}

/** 释放当前用例独占的静止句柄并清空输出
@param [in,out] handle 当前句柄，允许空
@return NI_OK
*/
static int32_t ReleaseFileFlowTest(NetInterfaceFileFlowHandle& handle)
{
    NetInterface::fileFlowDestroy(handle);
    handle = nullptr;
    return NI_OK;
}

bool NetInterfaceFileAuditTest::cApi()
{
    NetInterfaceFileInfo metadata = info(0, 1024, 2, 0);
    FILE_VERIFY(NetInterface::sha256(nullptr, 0, metadata.hash, 32) == NI_OK);
    uint8_t wire[160] = {};
    FILE_VERIFY(NetInterfaceFile::encodeInfo(metadata, wire, sizeof(wire)) == NI_OK);
    {
        NetInterfaceFileFlowHandle interrupted = nullptr;
        bool injected = false;
        try
        {
            NetFacadeTestOwner<NetInterfaceFileFlowHandle> cleanup(interrupted, ReleaseFileFlowTest);
            if (NetInterface::fileFlowCreateWire(wire, 160, 7, 0, 1000, 0, 1000, &interrupted) == NI_OK && interrupted != nullptr)
            {
                injected = true;
                throw std::runtime_error("intentional handle test interruption");
            }
        }
        catch (const std::runtime_error&)
        {
        }
        FILE_VERIFY(injected && interrupted == nullptr);
    }
    NetInterfaceFileFlowHandle receiver = nullptr;
    NetFacadeTestOwner<NetInterfaceFileFlowHandle> owner(receiver, ReleaseFileFlowTest);
    FILE_VERIFY(NetInterface::fileFlowCreateWire(wire, 159, 7, 0, 1000, 0, 1000, &receiver) == NI_PROTOCOL_ERROR && receiver == nullptr);
    FILE_VERIFY(NetInterface::fileFlowCreate(&metadata, 7, 2, 1000, 0, 1000, &receiver) == NI_INVALID_ARGUMENT && receiver == nullptr);
    FILE_VERIFY(NetInterface::fileFlowCreateWire(wire, 160, 7, 0, 1000, 0, 1000, &receiver) == NI_OK && receiver != nullptr);
    uint32_t fields[6] = {};
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(1);
    FILE_VERIFY(NetInterface::fileFlowWrite(receiver, fields, &bytes) == NI_NEED_MORE && bytes == nullptr && fields[2] == 0);
    FILE_VERIFY(NetInterface::fileFlowPeek(receiver, fields, &bytes) == NI_NEED_MORE && bytes == nullptr);
    FILE_VERIFY(NetInterface::fileFlowPeek(receiver, fields, reinterpret_cast<const uint8_t**>(fields)) == NI_INVALID_ARGUMENT);
    FILE_VERIFY(NetInterface::fileFlowWrite(receiver, fields, reinterpret_cast<const uint8_t**>(fields)) == NI_INVALID_ARGUMENT);
    NetInterfaceFileInfo snapshot = {};
    int32_t result = 99;
    FILE_VERIFY(NetInterface::fileFlowSnapshot(receiver, &snapshot, &result) == NI_OK && result == NI_OK && snapshot.total == 0);
    FILE_VERIFY(NetInterface::fileFlowSnapshot(receiver, &snapshot, reinterpret_cast<int32_t*>(&snapshot)) == NI_INVALID_ARGUMENT);
    FILE_VERIFY(NetInterface::fileFlowSnapshotWire(receiver, wire, 160, reinterpret_cast<int32_t*>(wire)) == NI_INVALID_ARGUMENT);
    FILE_VERIFY(NetInterface::fileFlowSnapshotWire(receiver, wire, 159, &result) == NI_BUFFER_TOO_SMALL);
    FILE_VERIFY(NetInterface::fileFlowSnapshotWire(receiver, wire, 160, &result) == NI_OK && result == NI_OK);
    FILE_VERIFY(NetInterface::fileFlowCancel(receiver, NI_OK) == NI_INVALID_ARGUMENT);
    FILE_VERIFY(NetInterface::fileFlowCancel(receiver, NI_CANCELLED) == NI_OK);
    FILE_VERIFY(NetInterface::fileFlowPeek(receiver, fields, &bytes) == NI_READY && fields[0] == NI_DATA_ACK && fields[5] == 88);
    NetInterfaceFileAck ack = {};
    FILE_VERIFY(NetInterfaceFile::parseAck(frame(metadata, NI_DATA_ACK, bytes, fields[5]), ack) == NI_OK && ack.flags == 2 && ack.result == NI_CANCELLED);
    FILE_VERIFY(NetInterface::fileFlowConsume(receiver) == NI_OK);
    FILE_VERIFY(NetInterface::fileFlowPeek(receiver, fields, &bytes) == NI_CANCELLED && bytes == nullptr && fields[5] == 0);
    ReleaseFileFlowTest(receiver);
    FILE_VERIFY(NetInterface::fileFlowRead(nullptr, fields) == NI_INVALID_ARGUMENT && fields[0] == 0);
    FILE_VERIFY(NetInterface::fileFlowConsume(nullptr) == NI_INVALID_ARGUMENT);
    NetInterface::fileFlowDestroy(nullptr);
    return true;
}

#if defined(_WIN32) && defined(_DEBUG)
int __cdecl NetInterfaceFileAuditTest::memoryHook(int operation, void* bytes, size_t, int block, long, const unsigned char*, int)
{
    if (s_fileAuditOwner.load(std::memory_order_relaxed) != CSystem::SystemThreadId())
    {
        return 1;
    }

    if (block != _NORMAL_BLOCK)
    {
        return 1;
    }
    if (operation == _HOOK_ALLOC || operation == _HOOK_REALLOC)
    {
        ++m_allocations;
        if (m_rejectAfter == 0)
        {
            return 0;
        }
        if (m_rejectAfter > 0)
        {
            --m_rejectAfter;
        }
    }
    if (operation == _HOOK_FREE && bytes != nullptr)
    {
        const size_t capacity = _msize_dbg(bytes, _NORMAL_BLOCK);
        const uint8_t* value = static_cast<const uint8_t*>(bytes);
        if (capacity >= 32)
        {
            uint32_t index = 0;
            while (index < 32 && value[index] == 0x5a)
            {
                ++index;
            }
            if (index == 32)
            {
                ++m_exposed;
            }
        }
        const uintptr_t start = reinterpret_cast<uintptr_t>(bytes);
        if (m_watchedAddress != 0 && m_watchedAddress >= start &&
            m_watchedAddress - start <= capacity &&
            m_watchedSize <= capacity - (m_watchedAddress - start))
        {
            ++m_observedFree;
            const size_t offset = static_cast<size_t>(m_watchedAddress - start);
            for (uint32_t index = 0; index < m_watchedSize; ++index)
            {
                if (value[offset + index] != 0)
                {
                    ++m_exposed;
                    break;
                }
            }
            m_watchedAddress = 0;
            m_watchedSize = 0;
        }
    }
    return 1;
}
#endif

#if defined(_WIN32) && defined(_DEBUG)
bool NetInterfaceFileAuditTest::memory()
{
    NetInterfaceFileInfo metadata = info(524288, 1024, 2, 0);
    bool created = false;
    uint32_t rejected = 0;
    for (int32_t step = 0; step < 16 && !created; ++step)
    {
        NetInterfaceFileFlowHandle handle = nullptr;
        m_rejectAfter = step;
        const _CRT_ALLOC_HOOK previous = _CrtSetAllocHook(memoryHook);
        const int32_t result = NetInterface::fileFlowCreate(&metadata, 7, 0, 1000, 0, 1000, &handle);
        _CrtSetAllocHook(previous);
        m_rejectAfter = -1;
        if (result == NI_OK)
        {
            created = handle != nullptr;
        }
        else
        {
            FILE_VERIFY(result == NI_NO_MEMORY && handle == nullptr);
            ++rejected;
        }
        NetInterface::fileFlowDestroy(handle);
    }
    FILE_VERIFY(created && rejected >= 2);
    uint8_t payload[1024] = {};
    std::memset(payload, 0x5a, sizeof(payload));
    uint8_t wire[1112] = {};
    NetInterfaceFileData data = {};
    data.bytes = payload;
    data.size = sizeof(payload);
    std::memcpy(data.token, metadata.token, 32);
    FILE_VERIFY(NetInterface::sha256(payload, sizeof(payload), data.hash, 32) == NI_OK);
    uint32_t required = 0;
    FILE_VERIFY(NetInterfaceFile::encodeData(data, wire, sizeof(wire), required) == NI_OK);
    for (uint32_t role = 0; role < 2; ++role)
    {
        NetInterfaceFileFlow flow(metadata, 7, role != 0, 1000);
        m_rejectAfter = 0;
        const _CRT_ALLOC_HOOK previous = _CrtSetAllocHook(memoryHook);
        const int32_t result = role ? flow.produced(0, payload, sizeof(payload)) : flow.accept(frame(metadata, NI_DATA, wire, sizeof(wire)));
        _CrtSetAllocHook(previous);
        m_rejectAfter = -1;
        FILE_VERIFY(result == NI_NO_MEMORY && flow.progress(1000) == NI_NO_MEMORY);
    }
    m_exposed = 0;
    uint32_t warmAllocations = 0;
    {
        // 先建立钩子作用域，再创建流；包括异常早退在内，观察必须持续到真实流析构。
        NetGatewayCrtHookScope hooks;
        _CrtSetAllocHook(memoryHook);
        NetInterfaceFileFlow receiver(metadata, 7, false, 1000);
        FILE_VERIFY(receiver.setWriteBatchChunks(2) == NI_OK);
        for (uint32_t batch = 0; batch < 256; ++batch)
        {
            m_allocations = 0;
            bool valid = true;
            for (uint32_t index = 0; index < 2; ++index)
            {
                data.offset = static_cast<uint64_t>(batch * 2 + index) * 1024;
                valid = valid && NetInterfaceFile::encodeData(data, wire, sizeof(wire), required) == NI_OK;
                valid = valid && receiver.accept(frame(metadata, NI_DATA, wire, sizeof(wire))) == NI_OK;
            }
            uint64_t offset = 0;
            uint32_t size = 0;
            const uint8_t* bytes = nullptr;
            valid = valid && receiver.writeRequest(offset, bytes, size) == NI_READY && size == 2048;
            valid = valid && receiver.written(offset, size, NI_OK) == NI_OK;
            NetInterfaceFrame ack = {};
            valid = valid && receiver.peekOutput(ack) == NI_READY && receiver.consumeOutput() == NI_OK;
            FILE_VERIFY(valid);
            if (batch != 0)
            {
                warmAllocations += m_allocations;
            }
        }
    }
    FILE_VERIFY(m_exposed == 0 && warmAllocations == 0);
    // 独立负对照：释放未擦除的真实分配，证明观察器确实能看到目标正文。
    m_exposed = 0;
    m_observedFree = 0;
    {
        NetGatewayCrtHookScope hooks;
        _CrtSetAllocHook(memoryHook);
        std::unique_ptr<uint8_t[]> unprotected(new uint8_t[64]);
        std::memset(unprotected.get(), 0x5a, 64);
        m_watchedAddress = reinterpret_cast<uintptr_t>(unprotected.get());
        m_watchedSize = 64;
    }
    FILE_VERIFY(m_observedFree == 1 && m_watchedAddress == 0 && m_exposed != 0);
    data.offset = 0;
    FILE_VERIFY(NetInterfaceFile::encodeData(data, wire, sizeof(wire), required) == NI_OK);
    for (uint32_t role = 0; role < 2; ++role)
    {
        m_exposed = 0;
        m_observedFree = 0;
        {
            NetGatewayCrtHookScope hooks;
            _CrtSetAllocHook(memoryHook);
            NetInterfaceFileFlow flow(metadata, 7, role != 0, 1000);
            const uint8_t* pending = nullptr;
            uint32_t pendingSize = 0;
            if (role != 0)
            {
                FILE_VERIFY(flow.produced(0, payload, sizeof(payload)) == NI_OK);
                NetInterfaceFrame output = {};
                NetInterfaceFileData decoded = {};
                FILE_VERIFY(flow.peekOutput(output) == NI_READY &&
                    NetInterfaceFile::parseData(output, decoded) == NI_OK);
                pending = decoded.bytes;
                pendingSize = decoded.size;
            }
            else
            {
                FILE_VERIFY(flow.accept(frame(metadata, NI_DATA, wire, sizeof(wire))) == NI_OK);
                uint64_t offset = 0;
                FILE_VERIFY(flow.writeRequest(offset, pending, pendingSize) == NI_READY && offset == 0);
            }
            FILE_VERIFY(pending != nullptr && pendingSize == sizeof(payload) &&
                std::memcmp(pending, payload, sizeof(payload)) == 0);
            m_watchedAddress = reinterpret_cast<uintptr_t>(pending);
            m_watchedSize = pendingSize;
            // 不调用 written 或 consumeOutput，正文保留到流析构时才清理。
        }
        FILE_VERIFY(m_observedFree == 1 && m_watchedAddress == 0 && m_exposed == 0);
    }
    return true;
}
#endif

bool NetInterfaceFileAuditTest::run()
{
#if defined(_WIN32) && defined(_DEBUG)
    NetGatewayCrtHookScope hooks;
    s_fileAuditOwner.store(CSystem::SystemThreadId(), std::memory_order_relaxed);
#endif
    m_checks=0;
#if defined(_WIN32) && defined(_DEBUG)
    // 精确CRT差量及故障注入仅在隔离main中执行。
#endif
    FILE_VERIFY(codec() && boundaries() && cApi());
#if defined(_WIN32) && defined(_DEBUG)
    FILE_VERIFY(memory());
#endif
    const uint32_t lengths[]={0,1,1023,1024,1025,8193,65537,262145};
    const uint32_t chunks[]={1024,4096,65536};
    const uint32_t windows[]={1,2,8};
    for(uint32_t a=0;a<8;++a)for(uint32_t b=0;b<3;++b)for(uint32_t c=0;c<3;++c)
    {
        FILE_VERIFY(transfer(lengths[a],chunks[b],windows[c],1,0));
        FILE_VERIFY(transfer(lengths[a],chunks[b],windows[c],windows[c],0));
        if(lengths[a]>=chunks[b]){FILE_VERIFY(transfer(lengths[a],chunks[b],windows[c],windows[c],chunks[b]));}
        FILE_VERIFY(transfer(lengths[a],chunks[b],windows[c],windows[c],lengths[a]));
    }
#if defined(_WIN32) && defined(_DEBUG)

#endif
    return true;
}

#undef FILE_VERIFY