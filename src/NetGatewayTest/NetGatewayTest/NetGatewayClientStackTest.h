#pragma once
#include <string>
#include <vector>

// Node/Wasm集成场景的C++桌面宿主：启动真实Guard，所有后台后代由本测试拥有。
class NetGatewayClientStackTest
{
public:
    /** 转交当前Guard公开配置并观察真实授权、STARTED及整树退出
    @param [in] arguments Manager配置参数，不含测试选择参数；控制根由父测试隔离
    @return 正常0，实际失败1，参数拒绝2；复用现存本批栈时只解绑本宿主
    */
    static int run(const std::vector<std::string>& arguments);
};