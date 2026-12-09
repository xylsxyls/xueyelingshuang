# LumaPlayer 流光播放器官网

源码位于 `src/LumaPlayerWebsite`，与桌面播放器项目独立。深色科技风格，使用项目原有图标、原创星环插画与播放器交互示意，适配手机和桌面。

官网包含中英文首页、下载中心、使用指南和网站隐私说明，共 8 个静态页面，以及 404 页面。正文、功能介绍、下载状态和常见问题均直接生成在 HTML 中，不依赖 JavaScript 才能读取。没有 npm、数据库、外部字体或公共 CDN 依赖，构建仅需 Python 3.6 或更新版本。

## 本地查看

Windows 双击 `start-preview.bat`，自动构建、检查并打开 `http://127.0.0.1:4180/`。

也可以在此目录运行：

```powershell
python build.py
python verify.py
python serve.py
```

按 Ctrl+C 关闭预览。也可直接打开 `cache/site/dist/index.html` 浏览中英文页面。要检查缺失路径的 404 响应，请用本地预览服务。

`cache/` 集中存放构建产物、预览检查记录和本地发布副本。提交前关闭预览并删除这一个目录即可。下次运行 `python build.py` 或双击 `start-preview.bat` 就会从源码重新生成网站。原始素材、安装包输入、`site.json` 和 `.openai/hosting.json` 放在缓存外。

## 下载状态：尚未接入正式安装包

官网按 `site.json` 的 `downloads` 配置展示下载按钮。目前三个平台的列表均为空，页面显示“准备发布”。桌面工程单独生成安装包后，可在此处配置要公开分发的版本。

准备好安装包后，把文件放到本项目 `packages/` 下，在 `site.json` 的 `downloads` 中添加配置。例如：

```json
{
  "windows": [
    {
      "label": "Windows x64 安装包",
      "version": "1.0",
      "file": "LumaPlayer-1.0-Windows-x64-Setup.exe",
      "source": "packages/LumaPlayer-1.0-Windows-x64-Setup.exe",
      "url": ""
    }
  ],
  "macos": [],
  "linux": []
}
```

将此对象用于替换 `site.json` 的 `downloads`，再运行构建和检查。构建器会复制文件到 `cache/site/dist/packages/`，自动计算大小及 SHA-256，并启用该平台的下载按钮。可提供可选 `sha256` 字段，构建时会拒绝与其不一致的文件。本地安装包的目标文件名须互不相同，包括仅大小写不同的名称。一个平台可配置多个架构或安装格式。

Linux 使用 `linux`，macOS 使用 `macos`，配置方式相同；`label` 标明实际架构与格式。Windows 当前发布脚本要求 Windows 10 / 11、Intel / AMD x64，不支持 ARM64 Windows。其他平台的要求请在实际安装包准备好后同步更新 `build.py` 中的说明。不要仅修改扩展名来伪造其他平台的安装包。

大安装包可以放在自有下载服务器或对象存储上。改用 HTTPS `url`，并提供实际的 `sha256` 与 `size_bytes`，不再填写本地 `source`。外链下载文件不会被复制进官网，远端文件应设置正确的下载响应头。构建器校验 URL 与元数据格式，但不会替你上传或验证远程文件内容；应在上线前验证链接和校验值。使用托管平台时请先核对单文件大小限制。

## 域名、上线与搜索收录

当前配置的临时网站地址：<https://lumaplayer-official.hanyt2021.chatgpt.site/>。是否已发布以及访问权限，应以本次交付中 Sites 的部署结果为准。

网站已准备 title、description、canonical、hreflang、Open Graph、PNG 分享图、SoftwareApplication JSON-LD、robots.txt 和 sitemap.xml。没有虚构下载量、用户评价、性能数字或备案号。

换正式域名时：

1. 将 `site.json` 的 `site_url` 改为实际的 HTTPS 域名，仅填写源站地址，不带路径。
2. 运行 `python build.py` 和 `python verify.py`。
3. 自有 Web 服务器上传 `cache/site/dist/` 里面的文件到站点根目录，Nginx 配置可参考 `deploy/nginx.conf.example`。使用 Sites 打包时以 `cache/site/` 为输入目录，该目录中有项目清单 `.openai/hosting.json` 和它指向的 `dist/`。预览记录位于此目录之外。
4. 确认首页、英文页、下载文件、`robots.txt` 和 `sitemap.xml` 可公开访问，页面返回 HTTP 200，缺失路径返回真正的 HTTP 404；不要给爬虫设置登录要求。
5. 在 [Google Search Console](https://search.google.com/search-console)、[Bing Webmaster Tools](https://www.bing.com/webmasters/) 和[百度搜索资源平台](https://ziyuan.baidu.com/)验证网站并提交 `/sitemap.xml`。验证时可把平台提供的元标签值填入 `site.json` 的 `verification.google`、`verification.bing`、`verification.baidu` 后重新构建；DNS 验证则在域名服务商完成。百度站点地图提交能力以账号实际权限为准。

全球访问与搜索收录、国内访问与搜索收录是不同问题。公开上线和 SEO 文件只能提供抓取基础，不能保证 Google、百度或必应立即收录，也不能保证排名、全球网络可达性或中国大陆访问质量。[Google 官方技术要求](https://developers.google.com/search/docs/essentials/technical)明确说明符合要求也不保证被收录。

如后续使用中国大陆托管，按接入商和主管部门要求办理相应备案；参见[阿里云备案文档](https://help.aliyun.com/zh/icp-filing/)。取得真实备案号后可在 `site.json` 填写 `icp_number`；公安备案需同时填写真实 `public_security_number` 与官方 `public_security_url`，页脚才会显示。

## 文件结构

```text
LumaPlayerWebsite/
├── site.json             域名、版本、下载与搜索站点验证配置
├── build.py              中英文静态网页生成器
├── verify.py             页面、链接、锚点、SEO 和安装包完整性检查
├── serve.py              仅用于本地预览的 HTTP 服务
├── start-preview.bat     Windows 一键预览
├── assets/               样式、交互、原图标、原创插画和分享图
├── packages/             后续存放实际安装包
├── deploy/               Nginx 部署示例
├── .openai/hosting.json  当前 Sites 项目身份与发布目录
└── cache/                可整体删除的本地文件
    ├── site/             Sites 发布输入（项目清单和 dist/ 静态网站）
    └── preview/          有预览截图、浏览器配置或历史发布副本时存放于此
```

页面演示包括播放动效、AB 区间展示、倍速/缩放标签切换与滑块，明确标注为交互示意。浏览器测试覆盖响应式布局、手机导航、键盘切换、无 JavaScript 的静态下载内容。实际播放与声音处理由桌面客户端完成。
