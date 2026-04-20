# Tools Index

项目路径:

`D:\esp-code\BLE-WIFI`

## 推荐入口

统一入口:

`D:\esp-code\BLE-WIFI\tools\toolbox.bat`

日常操作建议都从 `toolbox.bat` 进入。

快捷入口:

1. `D:\esp-code\BLE-WIFI\tools\launchers\quick\start_local_ai_stack.bat`
2. `D:\esp-code\BLE-WIFI\tools\launchers\quick\stop_local_ai_stack.bat`
3. `D:\esp-code\BLE-WIFI\tools\launchers\quick\local_ai_pipeline.bat`
4. `D:\esp-code\BLE-WIFI\tools\launchers\quick\train_local_model_helper.bat`

其中:

1. `start_local_ai_stack.bat` 会同时启动 broker、cloud API、cloud consumer、telemetry logger
2. `stop_local_ai_stack.bat` 会统一关闭这四个窗口

## 目录结构

### 根目录

保留核心 Python 工具和运行期文件:

`D:\esp-code\BLE-WIFI\tools`

例如:

1. `cloud_event_consumer.py`
2. `cloud_event_api.py`
3. `telemetry_logger.py`
4. `prepare_training_dataset.py`
5. `model_env.local.bat`

### 启动脚本

所有启动/停止辅助脚本归并到:

`D:\esp-code\BLE-WIFI\tools\launchers`

细分为:

1. `launchers\quick`
2. `launchers\internal\broker`
3. `launchers\internal\cloud`
4. `launchers\internal\telemetry`

### 说明文档

运维和使用说明归并到:

`D:\esp-code\BLE-WIFI\tools\docs`

## 分类映射

### 快捷入口

1. `launchers\quick\start_local_ai_stack.bat`
2. `launchers\quick\stop_local_ai_stack.bat`
3. `launchers\quick\local_ai_pipeline.bat`
4. `launchers\quick\train_local_model_helper.bat`

### Broker 相关

1. `launchers\internal\broker\start_local_broker.bat`
2. `launchers\internal\broker\stop_local_broker.bat`
3. `local_broker\broker.js`

### 云端复核与模型

1. `launchers\internal\cloud\start_cloud_tools.bat`
2. `launchers\internal\cloud\stop_cloud_tools.bat`
3. `cloud_event_consumer.py`
4. `cloud_event_api.py`
5. `cloud_model_bridge.py`
6. `cloud_rule_engine.py`
7. `query_cloud_events.py`
8. `update_cloud_event_status.py`
9. `test_model_bridge.py`

### 遥测采集与训练数据

1. `launchers\internal\telemetry\start_telemetry_logger.bat`
2. `launchers\internal\telemetry\stop_telemetry_logger.bat`
3. `launchers\internal\telemetry\open_telemetry_dataset.bat`
4. `launchers\internal\telemetry\prepare_training_dataset.bat`
5. `launchers\internal\telemetry\train_local_ai_model.bat`
6. `launchers\quick\train_local_model_helper.bat`
7. `launchers\quick\local_ai_pipeline.bat`
8. `telemetry_logger.py`
9. `prepare_training_dataset.py`
10. `train_local_ai_model.py`

### 配置

1. `model_env.local.bat`
2. `requirements-cloud.txt`

### 运行数据

1. `cloud_event.db`
2. `cloud_event_log.jsonl`
3. `telemetry_log.jsonl`
4. `telemetry_dataset.csv`
5. `telemetry_training_ready.csv`
6. `telemetry_training_summary.json`

## 实际使用规则

如果不确定该用哪个脚本:

1. run `toolbox.bat`
2. 只有在修改模型配置时才编辑 `model_env.local.bat`
3. 只有需要单独一键启动时才用 `launchers\quick`
4. `launchers\internal` 主要给维护和调试使用
