---
root: true
targets:
  - '*'
globs:
  - '**/*'
---

# Gameplay：YanGame 玩法开发

工程：`E:/UnrealEngine/Projecties/YanGame`；引擎源码：`E:/UnrealEngine6/Engine`。

项目仅使用 perforce 而非 git 进行版本控制。

默认使用简体中文进行交流与回复。

在创建 Unreal Engine skill 的时候写明哪些逻辑应该写在代码，哪些逻辑应该在编辑器创建 Data 或者蓝图进行配置。

除非用户明说，不然 PIE 测试均交给用户做

做的 plan 均放在 Agents/Gameplay/Docs/Plans 

工作时如果有踩坑、误导你的skill等不利于工作的立马将其写进 Agents/Gameplay/.rulesync/skills 这个文件夹的 skill里（你使用的skill都是从这里同步过去的，内容完全相同），不论是补充已有skil还是新建skill，不用过问我