#!/bin/sh
cd "$(dirname "$0")" || exit 1

chmod 777 ../CloudRebuild/CloudRebuild1.2 ../CloudRebuild/CloudRebuild1.2_arm64
chmod 777 ../FileReplace/FileReplace1.1
chmod 777 ../PerformanceTest/PerformanceTest1.0
chmod 777 ../ResourceFile/ResourceFile1.0
chmod 777 ../MessageTest/MessageTest1.0
chmod 777 ../FindText/FindText1.0
chmod 777 ../Launch/Launch1.0
chmod 777 ../NetServerManager/NetServerManager1.2 ../NetServerManager/NetServerManager1.2_arm64
chmod 777 ../LogTestServer/LogTestServer1.2
chmod 777 ../DtwsServer/DtwsServer1.1 ../DtwsServer/DtwsServer1.1_arm64
chmod 777 ../QuantServer/QuantServer1.1
chmod 777 ../CookServer/CookServer1.1
chmod 777 ../CookServer/CookHttpServer1.1
chmod 777 ../LumaPlayerServer/LumaPlayerServer1.1
chmod 777 ../SplitViewerServer/SplitViewerServer1.1
chmod 777 ../PdfReaderServer/PdfReaderServer1.1
chmod 777 ../BatchPrinterServer/BatchPrinterServer1.1
chmod 777 ../NetClientManager/NetClientManager1.2 ../NetClientManager/NetClientManager1.2_arm64
chmod 777 ../NetClientManager/NetClientManagerGuard1.2 ../NetClientManager/NetClientManagerGuard1.2_arm64
chmod 777 ../LogTest/LogTest1.3
chmod 777 ../LogSender/LogSendTest
chmod 777 ./*.sh
chmod 777 ../../*/*/*.sh
chmod 777 ../../*/*/*/*.sh
chmod 777 ../../src/DllTest/DllProduce1.2
chmod 777 ../../src/QtDllTest/DllProduce1.2
chmod 777 ../../tools/protobuf-3.3.0/bin/linux/x64/protoc ../../tools/protobuf-3.3.0/bin/arm/x86/protoc ../../tools/protobuf-3.3.0/bin/arm/x64/protoc
chmod 777 ../../tools/protobuf-3.19.3/bin/linux/x64/protoc ../../tools/protobuf-3.19.3/bin/arm/x86/protoc ../../tools/protobuf-3.19.3/bin/arm/x64/protoc
chmod 777 ../../tools/git/git-diff.sh

#sudo gedit /etc/profile
#export XUEYELINGSHUANG=/home/xylsxyls/xueyelingshuang/
#export CLOUD_REBUILD=/home/xylsxyls/xueyelingshuang/common/CloudRebuild/CloudRebuild1.2
#关闭文件
#source /etc/profile