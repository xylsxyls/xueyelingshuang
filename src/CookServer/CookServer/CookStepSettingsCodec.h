#pragma once
#include "CookModels.h"
class RapidJsonValue;

/** 准备时间、灶台设置的唯一JSON边界，兼容旧单步stove资源 */
class CookStepSettingsCodec
{
public:
    /** 读取排程实际灶台数；字段缺失兼容2台，类型或范围非法返回0。
    @param [in] json 排程请求体
    @return 1至8或非法标记0
    */
    static int32_t planStoveCount(const std::string& json);
    /** 读取完整新设置；旧输入不覆盖作者现有设置
    @param [in] value 步骤或个性化设置对象
    @param [in,out] task 已有标题、性质等步骤数据
    @param [out] message 字段失败原因
    @return 字段合法
    */
    static bool read(const RapidJsonValue& value, CookTask& task, std::string& message);
    /** 输出规范设置，旧stove资源转换为灶台1的单步使用
    @param [in,out] value 输出步骤对象
    @param [in] task 原步骤
    */
    static void write(RapidJsonValue& value, const CookTask& task);
    /** 获取有效的物理灶台与准备时间
    @param [in] task 原步骤，未显式设置时兼容resource=stove
    @return 值副本
    */
    static CookStepSettings effective(const CookTask& task);
    /** 规范前台准备为0并校验后台最少5秒，生成标题加具体操作播报
    @param [in,out] task 步骤
    @param [out] message 失败原因
    @return 时长合法
    */
    static bool normalize(CookTask& task, std::string& message);
    /** 读取有界的个性化准备及灶台覆盖；不接受重复步骤ID。
    @param [in] json 个性化对象
    @param [in,out] config 接收覆盖
    @param [out] message 校验失败原因
    @return 合法时true
    */
    static bool readOverrides(const std::string& json, PersonalizationConfig& config, std::string& message);
    /** 序列化覆盖数组
    @param [in] config 个性化设置
    @return JSON数组
    */
    static RapidJsonValue overridesToJson(const PersonalizationConfig& config);
    /** 按完整或短步骤ID应用设置
    @param [in] config 已验证个性化
    @param [in,out] task 目标步骤
    */
    static void applyOverrides(const PersonalizationConfig& config, CookTask& task);
private:
    /** 读取至多8个互异的实际灶台号
    @param [in] value 原对象
    @param [in] name 字段名
    @param [out] stoves 排序后的1至8编号
    @return 数组、类型及边界均合法
    */
    static bool readStoves(const RapidJsonValue& value, const char* name, std::vector<int32_t>& stoves);
};