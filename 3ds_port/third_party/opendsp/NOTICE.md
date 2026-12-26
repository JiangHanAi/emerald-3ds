# OpenDSP 开源 DSP 固件来源说明

- 上游项目：`Cellenseres/OpenDSP` (<https://github.com/Cellenseres/OpenDSP>)
- 固定版本：`v1.3.1`（commit `f115ee7564f1d09a3110bda4bdbd70a8d4cb7a63`）
- 开源协议：BSD 2-Clause（完整协议文本见同目录 `LICENSE`）
- 包含文件：`firmware/opendsp.cdc`（`222528` 字节，SHA-256 `0039935e1f4dc4962d7331f557a88c110beea3144276de1a477d4dec71c7e500`）
- 用途：作为 `ndspInit()` 在未找到 `sdmc:/3ds/dspfirm.cdc`（如新建模拟器或未导出 DSP 固件的实机）时的纯开源兜底 DSP 固件；若用户环境已存在 `dspfirm.cdc` 或 `hb:ndsp`，仍优先使用系统/用户自带固件。
