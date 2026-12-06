#pragma once
#include <string>

/** 验证早到唤醒、期限以及八生产者队列交付；由测试进程启动期配置等待宿主
@param [in] path 保留统一测试签名，本例不访问数据库
*/
void RunAccountExecutionTest(const std::string& path);