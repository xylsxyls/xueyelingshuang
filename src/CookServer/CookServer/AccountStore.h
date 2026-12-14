#pragma once
#include "CookModels.h"
#include "CookReviewRevision.h"
#include <map>
#include <set>
#include <string>
#include <vector>

class RapidJsonDocument;

/** 账号和业务状态仓库，第一期由CookStorageService承接Redis+MySQL快照存储
*/
class AccountStore
{
public:
    /** 读取管理员共用审核列表
    @param [in] userId 已认证调用者
    @param [in] state pending或processed
    @param [in] cursor 上一页末项版本ID，空为首页
    @param [in] count 请求条数，服务端限幅
    @param [out] result 列表与下一页游标
    @param [out] message 结果原因
    @return 有审核角色且参数有效返回true
    */
    bool listRecipeReviews(const std::string& userId, const std::string& state, const std::string& cursor, int32_t count,
        RapidJsonDocument& result, std::string& message);

    /** 读取作者或审核员可见的某一版及历史、上次通过内容
    @param [in] userId 已认证调用者
    @param [in] recipeId 菜谱ID，版本ID为空时选择最新投稿
    @param [in] reviewId 特定版本ID，可空
    @param [out] result 当前内容、历史与差异参考
    @param [out] message 结果原因
    @return 调用者为作者或审核员且目标有效返回true
    */
    bool getRecipeReview(const std::string& userId, const std::string& recipeId, const std::string& reviewId,
        RapidJsonDocument& result, std::string& message);

    /** 分页获取历史摘要，避免加载全部旧内容
    @param [in] userId 已认证的作者或审核员
    @param [in] recipeId 稳定菜谱ID
    @param [in] cursor 上一页末项版本ID，可空
    @param [in] count 请求条数
    @param [out] result 历史摘要及后续游标
    @param [out] message 失败原因
    @return 权限、游标和历史有效返回true
    */
    bool listRecipeReviewHistory(const std::string& userId, const std::string& recipeId, const std::string& cursor,
        int32_t count, RapidJsonDocument& result, std::string& message);

    /** 原子提交一个待审版本的通过或不通过决定，同步确认数据库
    @param [in] userId 已认证审核员
    @param [in] reviewId 本次决定针对的不可变投稿版本
    @param [in] decision approved或rejected
    @param [in] reason 可空UTF-8说明
    @param [out] result 实际版本状态与成功/冲突信息
    @param [out] message 结果原因
    @return 本次实际持久完成决定才返回true
    */
    bool decideRecipeReview(const std::string& userId, const std::string& reviewId, const std::string& decision,
        const std::string& reason, RapidJsonDocument& result, std::string& message);

    /** 读取本人创作的原始菜谱，不应用个人时长覆盖
    @param [in] userId 已认证的作者ID
    @param [in] recipeId 菜谱ID
    @param [out] recipe 原始菜谱及媒体引用
    @param [out] message 结果说明
    @return 本人作品存在时返回true
    */
    bool getCreationRecipe(const std::string& userId, const std::string& recipeId, Recipe& recipe, std::string& message);

    /** 仅提交已保存的本人草稿；版本比较和额度扣除在同一临界区完成。
    @param [in] userId 已认证作者
    @param [in] recipeId 稳定菜谱ID
    @param [in] revision 列表读取的已保存版本
    @param [out] recipe 实际提交后的版本及状态
    @param [out] message 成功或冲突原因
    @return 同步持久化成功或幂等重复提交为true
    */
    bool submitSavedCreation(const std::string &userId, const std::string &recipeId,
        const std::string &revision, Recipe &recipe, std::string &message);

    /** 按原始步骤ID更新标题、说明、用时及定价，保留其余菜谱字段
    @param [in] userId 已认证的作者ID
    @param [in] recipeId 菜谱ID
    @param [in] revision 客户端读取的版本，过期时拒绝
    @param [in] steps 原步骤的完整编辑列表
    @param [in] priceType free、coin或yuanbao，空字符串保留原定价
    @param [in] priceAmount 免费为0，收费为正整数
    @param [in] editorVersion 1仅原内容，2可完整编辑步骤身份、顺序和性质
    @param [in] mediaIds 本次新的原始媒体引用
    @param [in] mediaSpecified 是否实际提交媒体字段，false保留原值
    @param [in] coverImageId 本次正方形封面引用，可空
    @param [in] coverSpecified 是否实际提交封面字段
    @param [out] recipe 持久化成功后的菜谱
    @param [out] message 结果说明
    @return 校验及同步持久化成功时返回true
    */
    bool saveCreationSteps(const std::string& userId, const std::string& recipeId, const std::string& revision,
        const std::vector<CookTask>& steps, const std::string& priceType, int32_t priceAmount, int32_t editorVersion,
        Recipe& recipe, std::string& message, const std::vector<std::string>& mediaIds = std::vector<std::string>(), bool mediaSpecified = false,
        const std::string& coverImageId = "", bool coverSpecified = false);

	/** 加载状态并升级系统账号，在HTTP服务开放前调用
	@param [out] message 升级失败原因
	@return 成功返回true；身份冲突或持久化失败返回false
	*/
	bool initialize(std::string& message);

    /** 建立经AccountServer认证的业务资料，不校验客户端身份或授予VIP
    @param [in] userId AccountServer稳定ID
    @param [in] login AccountServer登录名
    @param [in] nickname 新用户昵称
    @param [out] account 可空，媒体只核验资料关联，其他业务取得完整快照
    @param [out] message 失败原因
    @return 身份关联及保存成功
    */
    bool attachVerifiedIdentity(const std::string& userId, const std::string& login, const std::string& nickname,
                                UserAccount* account, std::string& message);

    /** 导出本地旧凭据给停机迁移工具，只含已有盐/摘要，不含明文
    @param [out] json 有界本地迁移清单
    @param [out] message 失败原因
    @return 是否取得清单
    */
    bool exportLegacyCredentials(std::string& json, std::string& message);

	/** 替换本人头像引用，数据库提交失败保留旧引用
	@param [in] userId token所属用户ID
	@param [in] imageKey 服务端生成的图片键
	@param [out] oldKey 被替换的旧头像键，可为空
	@param [out] message 错误说明
	@return 持久化成功返回true
	*/
	bool updateAvatar(const std::string& userId, const std::string& imageKey,
	    std::string& oldKey, std::string& message);

	/** 读取当前头像键，不创建未知用户
	@param [in] userId 目标用户
	@param [out] imageKey 当前头像键
	@return 存在有效头像返回true
	*/
	bool getAvatarKey(const std::string& userId, std::string& imageKey);

	/** 构造函数
	*/
	AccountStore();

	/** 判断账号是否已经拥有指定菜谱
	@param [in] recipe 待判断的菜谱
	@param [in] account 待判断的账号
	@return 返回true表示账号已经拥有该菜谱
	*/
	static bool isRecipeOwned(const Recipe& recipe, const UserAccount& account);

	/** 注册账号并创建登录会话
	@param [in] accountName 登录账号名
	@param [in] password 登录密码
	@param [in] nickname 昵称
	@param [out] account 注册成功后的账号快照
	@param [out] token 登录token
	@param [out] expireInSeconds token剩余有效秒数
	@param [out] message 结果说明
	@return 返回是否注册成功
	*/
	bool registerAccount(const std::string& accountName,
	                     const std::string& password,
	                     const std::string& nickname,
	                     UserAccount& account,
	                     std::string& token,
	                     int32_t& expireInSeconds,
	                     std::string& message);

	/** 登录账号并创建登录会话
	@param [in] accountName 登录账号名
	@param [in] password 登录密码
	@param [out] account 登录成功后的账号快照
	@param [out] token 登录token
	@param [out] expireInSeconds token剩余有效秒数
	@param [out] message 结果说明
	@return 返回是否登录成功
	*/
	bool loginAccount(const std::string& accountName,
	                  const std::string& password,
	                  UserAccount& account,
	                  std::string& token,
	                  int32_t& expireInSeconds,
	                  std::string& message);

	/** 校验登录token
	@param [in] token 客户端传入的明文token
	@param [out] userId token所属用户ID
	@param [out] account token所属账号快照
	@param [out] message 失败说明
	@return 返回token是否有效
	*/
	bool validateToken(const std::string& token, std::string& userId, UserAccount& account, std::string& message);

	/** 注销登录token
	@param [in] token 客户端传入的明文token
	@return 返回是否找到并删除了会话
	*/
	bool logout(const std::string& token);

	/** 获取账号信息，不存在时会创建兼容demo账号
	@param [in] userId 用户ID，空字符串会被归一化为demo_user
	@return 返回账号快照
	*/
	UserAccount getAccount(const std::string& userId);
    /** 修改本人简介。@param [in] userId 鉴权账号 @param [in] introduction 最多20字UTF-8文本
    @param [out] message 错误说明 @return 保存成功 */
    bool updateIntroduction(const std::string& userId, const std::string& introduction, std::string& message);
	/** 读取公开昵称，不创建不存在的账号
	@param [in] userId 用户ID
	@return 返回已存在账号昵称；账号不存在时返回空字符串
	*/
	std::string getUserDisplayName(const std::string& userId);
	/** 加入或购买菜谱，支持金币、元宝和幂等键
	@param [in] userId 用户ID
	@param [in] recipeId 菜谱ID
	@param [in] idempotencyKey 幂等键，可为空
	@param [out] ok 返回操作是否成功
	@param [out] alreadyOwned 返回操作前是否已经拥有
	@param [out] message 结果说明
	@param [out] recipe 操作目标菜谱快照
	@return 返回操作后的账号快照
	*/
	UserAccount joinRecipe(const std::string& userId,
	                       const std::string& recipeId,
	                       const std::string& idempotencyKey,
	                       bool* ok,
	                       bool* alreadyOwned,
	                       std::string* message,
	                       Recipe* recipe);

	/** 购买菜谱，兼容早期接口，内部转为joinRecipe
	@param [in] userId 用户ID
	@param [in] recipeId 菜谱ID
	@param [out] ok 返回购买是否成功，可为空
	@param [out] message 返回给前端展示的结果说明，可为空
	@return 返回操作后的账号快照
	*/
	UserAccount purchaseRecipe(const std::string& userId, const std::string& recipeId, bool* ok, std::string* message);

	/** 执行每日签到
	@param [in] userId 用户ID
	@param [out] ok 返回操作是否成功
	@param [out] alreadyCheckedIn 返回今天是否已经签到过
	@param [out] message 结果说明
	@return 返回操作后的账号快照
	*/
	UserAccount checkin(const std::string& userId, bool* ok, bool* alreadyCheckedIn, std::string* message);

	/** 创建广告奖励token
	@param [in] userId 用户ID
	@param [out] adToken 广告奖励token
	@param [out] rewardCoins 奖励金币数
	@param [out] requiredSeconds 最短观看秒数
	@return 返回账号快照
	*/
	UserAccount startAdReward(const std::string& userId, std::string& adToken, int32_t& rewardCoins, int32_t& requiredSeconds);

	/** 完成广告奖励
	@param [in] userId 用户ID
	@param [in] adToken 广告奖励token
	@param [out] ok 返回操作是否成功
	@param [out] alreadyRewarded 返回是否已领取过
	@param [out] message 结果说明
	@return 返回操作后的账号快照
	*/
	UserAccount finishAdReward(const std::string& userId,
	                           const std::string& adToken,
	                           bool* ok,
	                           bool* alreadyRewarded,
	                           std::string* message);

	/** 切换收藏状态，targetType为空时按recipe处理
	@param [in] userId 用户ID
	@param [in] targetType 目标类型
	@param [in] targetId 目标ID
	@param [out] ok 返回操作是否成功
	@param [out] favorite 返回操作后是否已收藏
	@param [out] message 结果说明
	@return 返回操作后的账号快照
	*/
	UserAccount toggleFavorite(const std::string& userId,
	                           const std::string& targetType,
	                           const std::string& targetId,
	                           bool* ok,
	                           bool* favorite,
	                           std::string* message);

	/** 切换菜谱收藏状态，兼容早期接口
	@param [in] userId 用户ID
	@param [in] recipeId 菜谱ID
	@param [out] ok 返回操作是否成功
	@param [out] favorite 返回操作后是否已收藏，可为空
	@param [out] message 返回给前端展示的结果说明，可为空
	@return 返回操作后的账号快照
	*/
	UserAccount toggleFavorite(const std::string& userId, const std::string& recipeId, bool* ok, bool* favorite, std::string* message);

	/** 切换点赞状态
	@param [in] userId 用户ID
	@param [in] targetType 目标类型
	@param [in] targetId 目标ID
	@param [out] liked 返回操作后是否已点赞
	@return 返回操作是否成功
	*/
	bool toggleLike(const std::string& userId, const std::string& targetType, const std::string& targetId, bool& liked);

	/** 切换关注状态
	@param [in] userId 用户ID
	@param [in] targetUserId 被关注用户ID
	@param [out] following 返回操作后是否已关注
	@param [out] message 结果说明
	@return 返回操作是否成功
	*/
	bool toggleFollow(const std::string& userId, const std::string& targetUserId, bool& following, std::string& message);

	/** 查询当前账号关注和好友摘要
	@param [in] userId 用户ID
	@param [out] followingUsers 当前账号关注的用户列表
	@param [out] friendUsers 双向关注的好友列表
	*/
	void listSocialUsers(const std::string& userId,
	                     std::vector<UserContactInfo>& followingUsers,
	                     std::vector<UserContactInfo>& friendUsers);

	/** 发送站内私信
	@param [in] userId 发送者用户ID
	@param [in] targetUserId 接收者用户ID
	@param [in] text 私信正文
	@param [out] sentMessage 创建后的消息
	@param [out] message 结果说明
	@return 返回发送是否成功
	*/
	bool sendUserMessage(const std::string& userId,
	                     const std::string& targetUserId,
	                     const std::string& text,
	                     MessageInfo& sentMessage,
	                     std::string& message);

	/** 创建评论
	@param [in] userId 用户ID
	@param [in] targetType 目标类型
	@param [in] targetId 目标ID
	@param [in] content 评论内容
	@param [in] score 菜谱评分，0表示不评分
	@param [out] comment 创建后的评论
	@param [out] message 结果说明
	@return 返回操作是否成功
	*/
	bool createComment(const std::string& userId,
	                   const std::string& targetType,
	                   const std::string& targetId,
	                   const std::string& content,
	                   int32_t score,
	                   CommentInfo& comment,
	                   std::string& message);

	/** 查询评论列表
	@param [in] targetType 目标类型
	@param [in] targetId 目标ID
	@return 返回评论快照列表
	*/
	std::vector<CommentInfo> listComments(const std::string& targetType, const std::string& targetId);

	/** 查询站内消息
	@param [in] userId 用户ID
	@return 返回消息快照列表
	*/
	std::vector<MessageInfo> listMessages(const std::string& userId);

	/** 上传或登记视频元数据
	@param [in] userId 用户ID
	@param [in] mediaType 媒体类型
	@param [in] filePath 文件路径或占位路径
	@param [in] fileSizeBytes 文件字节数
	@param [out] video 创建的视频信息
	@param [out] message 结果说明
	@return 返回操作是否成功
	*/
	bool uploadVideo(const std::string& userId,
	                 const std::string& mediaType,
	                 const std::string& filePath,
	                 int32_t fileSizeBytes,
	                 VideoInfo& video,
	                 std::string& message);

	/** 发布视频并挂载菜谱
	@param [in] userId 用户ID
	@param [in] videoId 视频ID，可为空
	@param [in] caption 发布文案
	@param [in] recipeIds 挂载菜谱ID列表
	@param [out] video 发布后的视频信息
	@param [out] message 结果说明
	@return 返回操作是否成功
	*/
	bool publishVideo(const std::string& userId,
	                  const std::string& videoId,
	                  const std::string& caption,
	                  const std::vector<std::string>& recipeIds,
	                  VideoInfo& video,
	                  std::string& message, const std::string& coverImageId = "");

	/** 发布或保存自定义菜谱
	@param [in] userId 用户ID
	@param [in] sourceRecipe 菜谱数据
	@param [in] published 是否发布
	@param [out] recipe 保存后的菜谱
	@param [out] message 结果说明
	@return 返回是否成功
	*/
	bool saveCustomRecipe(const std::string& userId,
	                      const Recipe& sourceRecipe,
	                      bool published,
	                      Recipe& recipe,
	                      std::string& message);

	/** 保存菜谱个性化配置
	@param [in] userId 用户ID
	@param [in] config 个性化配置
	@param [out] message 结果说明
	@return 返回是否成功
	*/
	bool savePersonalization(const std::string& userId, const PersonalizationConfig& config, std::string& message);

	/** 同步本次做菜实际耗时到菜谱个性化配置
	@param [in] userId 用户ID
	@param [in] recipeDurationOverrides 每道菜的步骤耗时覆盖，外层key为recipeId，内层key为步骤ID或短ID
	@param [out] updatedRecipeCount 更新的菜谱数量
	@param [out] updatedTaskCount 更新的步骤数量
	@param [out] message 结果说明
	@return 返回是否成功
	*/
	bool syncPersonalizationDurations(const std::string& userId,
	                                  const std::map<std::string, std::map<std::string, int32_t>>& recipeDurationOverrides,
	                                  int32_t& updatedRecipeCount,
	                                  int32_t& updatedTaskCount,
	                                  std::string& message);

	/** 重置菜谱个性化配置
	@param [in] userId 用户ID
	@param [in] recipeId 菜谱ID
	@param [out] message 结果说明
	@return 返回是否成功
	*/
	bool resetPersonalization(const std::string& userId, const std::string& recipeId, std::string& message);

	/** 分享菜谱个性化配置
	@param [in] userId 用户ID
	@param [in] recipeId 菜谱ID
	@param [out] shareId 分享ID
	@param [out] message 结果说明
	@return 返回是否成功
	*/
	bool sharePersonalization(const std::string& userId, const std::string& recipeId, std::string& shareId, std::string& message);

	/** 应用他人分享的菜谱个性化配置
	@param [in] userId 用户ID
	@param [in] shareId 分享ID
	@param [out] config 应用后的配置
	@param [out] message 结果说明
	@return 返回是否成功
	*/
	bool applySharedPersonalization(const std::string& userId, const std::string& shareId, PersonalizationConfig& config, std::string& message);

	/** 查询用户可见菜谱列表，已拥有菜谱会应用个性化配置
	@param [in] userId 用户ID
    @param [in] includeCreationDrafts 是否以作者最新私有投稿替换其公开版
	@return 返回菜谱快照列表
	*/
	std::vector<Recipe> listRecipesForUser(const std::string& userId, bool includeCreationDrafts = false);

	/** 查询单个菜谱，已拥有菜谱会应用个性化配置
	@param [in] userId 用户ID
	@param [in] recipeId 菜谱ID
	@param [in] requireOwned 是否要求用户已拥有
	@param [out] recipe 菜谱快照
	@param [out] message 结果说明
	@return 返回是否找到并满足权限
	@param [in] includeMedia 是否补充媒体展示信息，纯排程摘要不扫描媒体目录
    */
	bool getRecipeForUser(const std::string& userId, const std::string& recipeId, bool requireOwned, Recipe& recipe, std::string& message, bool includeMedia = true);

	/** 查询单个菜谱的原始步骤和当前个性化配置，不应用禁用和耗时覆盖
	@param [in] userId 用户ID
	@param [in] recipeId 菜谱ID
	@param [out] recipe 原始菜谱快照
	@param [out] config 当前个性化配置，不存在时返回空配置
	@param [out] hasConfig 是否已有个性化配置
	@param [out] message 结果说明
	@return 返回是否找到并满足权限
	*/
	bool getPersonalizationDetail(const std::string& userId,
	                              const std::string& recipeId,
	                              Recipe& recipe,
	                              PersonalizationConfig& config,
	                              bool& hasConfig,
	                              std::string& message);

	/** 记录一次做菜结果
	@param [in] userId 用户ID
	@param [in] planId 排程ID
	@param [in] recipeIds 本次菜谱ID列表
	@param [in] imagePath 成果图片路径或占位值
	@param [out] message 结果说明
	@return 返回是否成功
	*/
	bool recordCookResult(const std::string& userId,
	                      const std::string& planId,
	                      const std::vector<std::string>& recipeIds,
	                      const std::string& imagePath,
	                      std::string& message);

	/** 查询首页视频流，本期用未看过视频随机选择，后续推荐算法只替换这里
	@param [in] userId 用户ID
	@param [in] count 需要返回的视频数量
	@param [in] excludeVideoIds 客户端当前已持有的视频ID，避免一页内重复
	@param [in] mode liked筛选喜欢；favorite筛选视频收藏；collection合并视频与关联菜谱收藏；created筛选本人的已发布作品；空字符串表示推荐流
	@param [in] avoidVideoId 本次返回时尽量避开的当前视频ID
	@param [out] resetSeen 返回本次是否因为看完全部视频而重置了看过状态
	@return 返回视频列表
	*/
	std::vector<VideoInfo> listFeedVideosForUser(const std::string& userId,
	                                             int32_t count,
	                                             const std::set<std::string>& excludeVideoIds,
	                                             const std::string& mode,
	                                             const std::string& avoidVideoId,
	                                             bool& resetSeen);

	/** 标记用户已看过某视频
	@param [in] userId 用户ID
	@param [in] videoId 视频ID
	@param [out] watchedAtSeconds 标记时间
	@param [out] message 结果说明
	@return 返回是否成功
	*/
	bool markVideoWatched(const std::string& userId,
	                      const std::string& videoId,
	                      int32_t& watchedAtSeconds,
	                      std::string& message);

	/** 查询可播放视频文件
	@param [in] videoId 视频ID
	@param [out] video 视频元数据
	@param [out] filePath 本机文件路径
	@param [out] contentType HTTP内容类型
    @param [in] viewerUserId 可选已认证调用者，空值只能读取公开媒体
	@return 返回是否找到且文件存在
	*/
    bool getVideoFile(const std::string& videoId, VideoInfo& video, std::string& filePath, std::string& contentType,
        const std::string& viewerUserId = "");

    /** 为后台处理复制已知视频源，不改变原片、发布或审核状态
    @param [in,out] after 上次扫描的ID，空值从头开始，到达末尾后清空
    @return 一页内最多64项服务端路径，禁止返回给客户端
    */
    std::vector<VideoInfo> videoOptimizationSources(std::string& after);

	/** 统计目标点赞数
	@param [in] targetType 目标类型
	@param [in] targetId 目标ID
	@return 返回点赞数
	*/
	int32_t countTargetLikes(const std::string& targetType, const std::string& targetId);

	/** 统计目标评论数
	@param [in] targetType 目标类型
	@param [in] targetId 目标ID
	@return 返回评论数
	*/
	int32_t countTargetComments(const std::string& targetType, const std::string& targetId);


    /** 判断是否免费。@param [in] recipe 菜谱 @return 是否免费 */
    static bool isRecipeFree(const Recipe& recipe);
    /** 判断菜单归属。@param [in] recipe 菜谱 @param [in] account 账号 @return 是否已加入 */
    static bool isRecipeInMenu(const Recipe& recipe, const UserAccount& account);
    /** 购买并绑定幂等键。@param [in] userId 用户 @param [in] recipeId 菜谱 @param [in] key 幂等键
    @param [out] ok 成功 @param [out] alreadyOwned 原权限 @param [out] message 说明 @param [out] recipe 快照 @return 账号 */
    UserAccount purchaseRecipeWithKey(const std::string& userId, const std::string& recipeId, const std::string& key,
        bool* ok, bool* alreadyOwned, std::string* message, Recipe* recipe);
    /** 移出非购买菜。@param [in] userId 用户 @param [in] recipeId 菜谱 @param [out] message 说明 @return 成功 */
    bool removeMenuRecipe(const std::string& userId, const std::string& recipeId, std::string& message);
    /** 查看后前移已有菜单项。@param [in] userId 用户 @param [in] recipeId 菜谱 */
    void touchMenuRecipe(const std::string& userId, const std::string& recipeId);
    /** 只读公开资料。@param [in] viewerId 查看者 @param [in] targetId 作者 @param [out] info 公开字段 @return 存在 */
    bool getPublicProfile(const std::string& viewerId, const std::string& targetId, UserContactInfo& info, bool includeStatistics = true);
    /** 查询自己的粉丝。@param [in] userId 用户 @return 粉丝列表 */
    std::vector<UserContactInfo> listFollowers(const std::string& userId);
    /** 查询与一个用户的私信。@param [in] userId 用户 @param [in] peerId 对方 @return 双向消息 */
    std::vector<MessageInfo> listConversation(const std::string& userId, const std::string& peerId);
    /** 标记自己的入站消息已读。@param [in] userId 用户 @param [in] peerId 对方 */
    void readConversation(const std::string& userId, const std::string& peerId);

private:
    /** 取得作者最新内容，其他查询仍使用公开通过版本
    @param [in] userId 作者身份
    @param [in] recipeId 菜谱ID
    @return 借用内容指针，锁释放前有效，目标不属于作者则为空
    */
    const Recipe* findCreationRecipeNoLock(const std::string& userId, const std::string& recipeId) const;

    /** 补充作者实际审核状态及每日剩余额度
    @param [in] userId 查看身份
    @param [in,out] recipe 待装饰的作者内容
    */
    void decorateCreationNoLock(const std::string& userId, Recipe& recipe);

    /** 准备并原子持久保存作者内容或投稿
    @param [in] userId 作者身份
    @param [in,out] recipe 已规范身份的完整内容，成功带新版本
    @param [in] alias 首次创建的客户端请求标识，用于幂等映射，可空
    @param [in] publish 是否正式投稿，false仅存草稿
    @param [out] message 结果原因
    @return 角色、额度、媒体、差异及实际持久保存成功返回true
    */
    bool submitCreationNoLock(const std::string& userId, Recipe& recipe, const std::string& alias, bool publish, std::string& message);

    /** 重建不可变投稿版本，拒绝缺失父链和损坏差异
    @param [in] reviewId 版本ID
    @param [out] recipe 重建的完整版本
    @param [out] message 结果原因
    @return 完整合法版本存在返回true
    */
    bool restoreReviewNoLock(const std::string& reviewId, Recipe& recipe, std::string& message) const;

    /** 读取时重建每菜历史索引并核对连续提交序号
    @return 所有持久历史均有效返回true
    */
    bool rebuildReviewIndexesNoLock();

    /** 计算当前用户北京时间自然日的额度行键
    @param [in] userId 用户身份
    @return 由服务端时钟、配置时区及用户生成的键
    */
    std::string submissionDayKeyNoLock(const std::string& userId) const;

    /** 校验新的公开版本能保留有效个性化；只准备不修改
    @param [in] recipe 将公开的原始版本
    @param [out] personal 个人配置更新
    @param [out] shared 分享快照更新
    @param [out] message 冲突原因
    @return 合并合法返回true
    */
    bool preparePublicationNoLock(const Recipe& recipe, std::map<std::string, PersonalizationConfig>& personal,
        std::map<std::string, PersonalizationConfig>& shared, std::string& message) const;

    /** 将已准备的配置更新或回滚原值，调用方持锁
    @param [in] personal 个人配置
    @param [in] shared 分享配置
    */
    void writePersonalizationsNoLock(const std::map<std::string, PersonalizationConfig>& personal,
        const std::map<std::string, PersonalizationConfig>& shared);

    /** 查询审核角色，不根据客户端身份字段判断
    @param [in] userId 已认证身份
    @return admin或super_admin返回true
    */
    bool reviewerNoLock(const std::string& userId) const;

    /** 验证一个媒体文件的读取权限
    @param [in] userId 可空，空仅能读公开媒体
    @param [in] video 媒体记录
    @return 公开、本人或审核相关内容的审核员返回true
    */
    bool readableMediaNoLock(const std::string& userId, const VideoInfo& video) const;

    /** 兼容旧菜单并补齐系统免费菜。@param [in,out] account 账号；调用方持锁 */
    void refreshMenuNoLock(UserAccount& account) const;
    /** 解析原视频。@param [in,out] recipe 菜谱；调用方持锁 */
    void decorateRecipeMediaNoLock(Recipe& recipe);
	/** 归一化用户ID
	@param [in] userId 用户ID
	@return 返回可用于持久化的用户ID
	*/
	std::string normalizeUserId(const std::string& userId) const;

	/** 归一化登录账号
	@param [in] accountName 登录账号名
	@return 返回去掉首尾空白后的账号名
	*/
	std::string normalizeAccountNameNoLock(const std::string& accountName) const;

	/** 按分隔符拆分账号状态行，保留空字段，调用方必须已持有锁
	@param [in] text 待拆分文本
	@param [in] delimiter 分隔符
	@return 返回拆分后的字段列表
	*/
	std::vector<std::string> splitKeepEmptyNoLock(const std::string& text, char delimiter) const;

	/** 兼容旧版本内置菜谱ID，调用方必须已持有锁
	@param [in] recipeId 菜谱ID
	@return 返回当前版本使用的菜谱ID
	*/
	std::string normalizeRecipeIdNoLock(const std::string& recipeId) const;

	/** 批量插入菜谱ID，插入前会做旧版本ID兼容，调用方必须已持有锁
	@param [out] recipeIds 待写入的菜谱ID集合
	@param [in] sourceRecipeIds 原始菜谱ID列表
	*/
	void insertRecipeIdsNoLock(std::set<std::string>& recipeIds, const std::vector<std::string>& sourceRecipeIds) const;

	/** 给账号补齐默认拥有菜谱和历史购买菜谱，调用方必须已持有锁
	@param [in,out] account 待补齐账号
	*/
	void refreshOwnedRecipesNoLock(UserAccount& account) const;

	/** 在未加载时从Redis+MySQL读取账号数据，调用方必须已持有锁
	*/
	void loadIfNeededNoLock();

	/** 将内存中的账号数据写回Redis+MySQL，调用方必须已持有锁
	@param [in] durable 为true时同步确认MySQL提交
	@return 存储层接受或同步提交成功返回true
	*/
	bool saveNoLock(bool durable = false);

	/** 确保账号存在，调用方必须已持有锁
	@param [in] userId 用户ID
	@return 返回可修改的账号引用
	*/
	UserAccount& ensureNoLock(const std::string& userId);

	/** 构建用户关系摘要，调用方必须已持有锁
	@param [in] viewer 当前查看账号
	@param [in] target 被查看账号
	@return 返回关系摘要
	*/
	UserContactInfo makeContactInfoNoLock(const UserAccount& viewer, const UserAccount& target) const;

	/** 统计目标账号粉丝数，调用方必须已持有锁
	@param [in] targetUserId 目标用户ID
	@return 返回粉丝数
	*/
	int32_t countFollowersNoLock(const std::string& targetUserId) const;

	/** 查找基础菜谱，优先查用户自定义菜谱，再查系统目录，调用方必须已持有锁
	@param [in] recipeId 菜谱ID
	@return 返回菜谱指针，未找到返回nullptr
	*/
	const Recipe* findBaseRecipeNoLock(const std::string& recipeId) const;

	/** 同步res/video目录中的视频到内存视频表，调用方必须已持有锁
	@param [in] force 是否忽略扫描间隔强制同步
	*/
	void syncResourceVideosNoLock(bool force);

	/** 将配置或数据库中的视频路径解析成本机绝对路径，调用方必须已持有锁
	@param [in] path 视频路径
	@return 返回本机文件路径
	*/
	std::string resolveVideoFilePathNoLock(const std::string& path) const;

	/** 清理已过期的视频观看记录，调用方必须已持有锁
	@param [in,out] account 用户账号
	@param [in] nowSeconds 当前Unix秒
	*/
	void pruneExpiredVideoSeenNoLock(UserAccount& account, int32_t nowSeconds) const;

	/** 计算视频推荐随机分数，调用方必须已持有锁
	@param [in] userId 用户ID
	@param [in] videoId 视频ID
	@param [in] seed 本轮随机种子
	@return 返回用于排序的分数文本
	*/
	std::string videoRecommendScoreNoLock(const std::string& userId, const std::string& videoId, const std::string& seed) const;

	/** 将用户个性化配置应用到菜谱副本，调用方必须已持有锁
	@param [in] userId 用户ID
	@param [in,out] recipe 菜谱副本
	*/
	void applyPersonalizationNoLock(const std::string& userId, Recipe& recipe) const;

	/** 构建存储用菜谱JSON
	@param [in] recipe 菜谱数据
	@return 返回JSON文本
	*/
	std::string recipeToStorageJsonNoLock(const Recipe& recipe) const;

	/** 构建存储用个性化JSON
	@param [in] config 个性化配置
	@return 返回JSON文本
	*/
	std::string personalizationToStorageJsonNoLock(const PersonalizationConfig& config) const;

	/** 从JSON解析个性化配置
	@param [in] userId 用户ID
	@param [in] recipeId 菜谱ID
	@param [in] json JSON文本
	@param [out] config 个性化配置
	@return 返回是否解析成功
	*/
	bool personalizationFromStorageJsonNoLock(const std::string& userId,
	                                          const std::string& recipeId,
	                                          const std::string& json,
	                                          PersonalizationConfig& config) const;

	/** 创建登录会话，调用方必须已持有锁
	@param [in] userId 用户ID
	@param [out] token 登录token
	@param [out] expireInSeconds token剩余有效秒数
	*/
	void createSessionNoLock(const std::string& userId, std::string& token, int32_t& expireInSeconds);

	/** 添加站内消息，调用方必须已持有锁
	@param [in] fromUserId 发送者用户ID
	@param [in] toUserId 接收者用户ID
	@param [in] type 消息类型
	@param [in] title 标题
	@param [in] text 正文
	*/
	void addMessageNoLock(const std::string& fromUserId,
	                      const std::string& toUserId,
	                      const std::string& type,
	                      const std::string& title,
	                      const std::string& text);

	/** 获取当前Unix秒
	@return 返回当前时间
	*/
	int32_t nowSecondsNoLock() const;

	/** 获取当前本地日期
	@return 返回YYYYMMDD格式日期
	*/
	std::string todayTextNoLock() const;

	/** 构造内部ID
	@param [in] prefix ID前缀
	@return 返回唯一性足够的ID
	*/
	std::string makeIdNoLock(const std::string& prefix);

	/** 构造哈希文本
	@param [in] text 待哈希文本
	@return 返回十六进制哈希
	*/
	std::string hashTextNoLock(const std::string& text) const;

	/** 替换不适合写入制表符快照文本的字符
	@param [in] text 原始文本
	@return 返回安全字段文本
	*/
	std::string safeFieldNoLock(const std::string& text) const;

	/** 生成目标集合key
	@param [in] targetType 目标类型
	@param [in] targetId 目标ID
	@return 返回集合key
	*/
	std::string targetKeyNoLock(const std::string& targetType, const std::string& targetId) const;

private:
	/** 迁移旧系统用户ID的所有关联，调用方必须持有锁并在启动期间执行
	@param [out] changed 是否迁移了旧数据
	@param [out] message 失败原因
	@return 返回是否没有身份或个性化键冲突
	*/
	bool migrateSystemIdNoLock(bool& changed, std::string& message);
    /** 迁移审核历史和额度中的旧系统用户引用，冲突拒绝覆盖。
    @param [out] changed 是否替换了身份引用
    @param [out] message 冲突原因
    @return 身份引用验证及迁移成功返回true
    */
    bool migrateReviewIdentityNoLock(bool& changed, std::string& message);

	// 保护仓库内存表和加载状态
	// Accessed only by the owning CookAccountOwner executor.
	// 已加载的账号表，key为用户ID
	std::map<std::string, UserAccount> m_accounts;
	// 登录账号到用户ID索引
	std::map<std::string, std::string> m_accountIndex;
	// token哈希到登录会话索引
	std::map<std::string, AuthSessionInfo> m_sessions;
	// 广告奖励记录
	std::map<std::string, AdRewardInfo> m_adRewards;
	// 用户自定义菜谱
	std::map<std::string, Recipe> m_customRecipes;
    // 作者最新草稿/待审/驳回内容，公开查询不使用此表
    std::map<std::string, Recipe> m_creationDrafts;
    // 每道有历史的菜仅保留一份初始基线
    std::map<std::string, std::string> m_reviewBases;
    // 唯一投稿版本及其差异、唯一审核决定
    std::map<std::string, CookReviewRevision> m_recipeReviews;
    // 每菜按提交序号的版本索引，加载时由持久记录恢复
    std::map<std::string, std::vector<std::string>> m_recipeReviewOrder;
    // 用户与客户端首次请求标识到服务端菜谱ID，避免丢响应后重复新建
    std::map<std::string, std::string> m_creationAliases;
    // 用户/自然日行到当日涉及的菜及修改次数；新菜首发次数为0
    std::map<std::string, std::map<std::string, int32_t>> m_submissionUsage;
	// 评论列表
	std::vector<CommentInfo> m_comments;
	// 站内消息列表
	std::vector<MessageInfo> m_messages;
	// 视频元数据表
	std::map<std::string, VideoInfo> m_videos;
	// 是否已经同步过res/video资源目录
	bool m_resourceVideosSynced;
	// 上次同步res/video资源目录的Unix秒
	int32_t m_lastResourceVideoSyncSeconds;
	// 用户个性化配置，key为userId|recipeId
	std::map<std::string, PersonalizationConfig> m_personalizations;
	// 已分享个性化配置，key为shareId
	std::map<std::string, PersonalizationConfig> m_sharedPersonalizations;
	// 成功幂等键集合
	std::set<std::string> m_idempotencyKeys;
	// 内部ID序列
	int32_t m_sequence;
	// 是否已经尝试加载过Redis+MySQL状态快照
	bool m_loaded;
	// 快照读取失败时拒绝启动，避免把故障当成新数据库覆盖旧数据。
	bool m_loadFailed;
};
