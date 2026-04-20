# BLE-WIFI 鎿嶄綔涓庤仈璋冭鏄?
閫傜敤宸ョ▼锛歚D:\esp-code\BLE-WIFI`

## 1. 鎺ㄨ崘淇濈暀鐨勮鏄庢枃浠?
褰撳墠宸ョ▼寤鸿淇濈暀浠ヤ笅璇存槑鏂囦欢锛?
1. `PROJECT_PROGRESS_2026-04-05.md`
   - 璁板綍椤圭洰瀹屾垚搴︿笌鍚庣画鏂瑰悜
2. `CLOUD_AI_MINIMAL_ARCHITECTURE.md`
   - 璁板綍浜戠澧炲己 AI 鐨勬€讳綋鏋舵瀯
3. `CLOUD_AI_MODEL_NEXT_STEP.md`
   - 璁板綍鐪熷疄妯″瀷鎺ュ叆涓?ESP32-S3 绔晶鍔犻€熻竟鐣?4. `tools/docs/README_CLOUD_EVENT_CONSUMER.md`
   - 璁板綍浜戠浜嬩欢娑堣垂鑰呬笌鏁版嵁搴?API 閾捐矾
5. `tools/docs/TOOLBOX_USAGE.md`
   - 璁板綍宸ュ叿绠辫剼鏈殑甯哥敤鎿嶄綔
6. `tools/model_env.local.bat`
   - 璁板綍鐪熷疄妯″瀷鎺ュ叆鎵€闇€鐨勬湰鏈虹幆澧冨彉閲?
## 2. 涓€閿伐鍏峰叆鍙?
缁熶竴浣跨敤锛?
`D:\esp-code\BLE-WIFI\tools\toolbox.bat`

杩愯鏂瑰紡锛?
```powershell
D:\esp-code\BLE-WIFI\tools\toolbox.bat
```

## 3. 甯歌浣跨敤鍦烘櫙

### 3.1 鏈湴 Broker 鑱旇皟

閫傜敤浜庯細

1. 缃戦〉绔湪褰撳墠鐢佃剳鎵撳紑
2. 浣犲笇鏈涚數鑴戣嚜宸辨彁渚?MQTT Broker

鎿嶄綔椤哄簭锛?
1. 杩愯 `toolbox.bat`
2. 閫夋嫨 `1`
   - 鍚姩鏈湴 Broker
3. 閫夋嫨 `5`銆乣6` 鎴?`8`
   - `5`锛氳鍒欐ā寮?   - `6`锛歁ock 妯″瀷妯″紡
   - `8`锛氱湡瀹炴ā鍨嬫ā寮?4. 鎵撳紑缃戦〉 `dashboard.html`
5. 鍦ㄧ綉椤典腑纭锛?   - MQTT 宸茶繛鎺?   - Cloud API Base = `http://127.0.0.1:8765`

### 3.2 灞€鍩熺綉 Broker 鑱旇皟

閫傜敤浜庯細

1. 鎺ユ敹绔凡缁忓湪杩炴帴灞€鍩熺綉涓殑 MQTT Broker
2. 鐢佃剳鍙礋璐ｈ窇浜戠宸ュ叿鍜岀綉椤?
鎿嶄綔椤哄簭锛?
1. 杩愯 `toolbox.bat`
2. 閫夋嫨 `3`銆乣4` 鎴?`7`
   - `3`锛氳鍒欐ā寮?   - `4`锛歁ock 妯″瀷妯″紡
   - `7`锛氱湡瀹炴ā鍨嬫ā寮?3. 鎵撳紑缃戦〉 `dashboard.html`
4. 鍦ㄧ綉椤典腑纭锛?   - Cloud API Base = `http://127.0.0.1:8765`

## 4. 瑙勫垯妯″紡涓?Mock 妯″瀷妯″紡

### 4.1 瑙勫垯妯″紡

鐗圭偣锛?
1. 鍙娇鐢ㄧ幇鏈変簯绔鍒欏鏍?2. 涓嶅惎鐢ㄦā鍨嬪寮?3. 鏇撮€傚悎鏃ュ父绋冲畾鑱旇皟

### 4.2 Mock 妯″瀷妯″紡

鐗圭偣锛?
1. 浼氬啓鍏?`model_assessment / model_reason / model_action`
2. 鐢ㄤ簬楠岃瘉鈥滄ā鍨嬪寮洪摼璺€濇槸鍚︽墦閫?3. 涓嶆槸鏈€缁堢湡瀹炲ぇ妯″瀷

### 4.3 鐪熷疄妯″瀷妯″紡

鐗圭偣锛?
1. 璋冪敤鐪熷疄 OpenAI 鍏煎妯″瀷鎺ュ彛
2. 褰撳墠宸叉寜鐏北寮曟搸 VEI 鎺ュ彛褰㈠紡棰勭暀閰嶇疆
3. 鍚姩鍓嶉渶瑕佸厛濉啓 `tools/model_env.local.bat`

褰撳墠鎺ㄨ崘閰嶇疆锛?
1. `BLE_WIFI_LLM_BASE_URL=https://ai-gateway.vei.volces.com/v1`
2. `BLE_WIFI_LLM_MODEL=doubao-seed-1.6-thinking`
3. `BLE_WIFI_LLM_API_KEY=浣犵殑鐪熷疄瀵嗛挜`

## 5. 濡備綍纭浜戠宸ュ叿姝ｅ父宸ヤ綔

### 5.1 鐪嬬粓绔獥鍙?
姝ｅ父鎯呭喌涓嬩細寮瑰嚭涓や釜绐楀彛锛?
1. `BLE-WIFI Cloud Consumer`
2. `BLE-WIFI Cloud API`

### 5.2 鐪嬫暟鎹簱

鍙湪宸ュ叿绠遍噷閫夋嫨 `8` 鏌ョ湅鏈€杩戜簨浠躲€?
涔熷彲浠ユ墜鍔ㄨ繍琛岋細

```powershell
D:\espressif\Espressif\python_env\idf5.3_py3.11_env\Scripts\python.exe D:\esp-code\BLE-WIFI\tools\query_cloud_events.py --limit 10
```

### 5.3 鐪嬬綉椤?
缃戦〉涓簲鑳界湅鍒帮細

1. 鍦ㄧ嚎璁惧鏁版嵁
2. AI 鍒ゅ畾缁撴灉
3. 浜戠澶嶆牳缁撴灉
4. 濡傛灉鍚敤浜?Mock 妯″紡锛屽悗缁繕鍙互鏄剧ず妯″瀷澧炲己缁撴灉

## 6. 澶氳澶囪仈璋冨缓璁?
1. 姣忎釜鍙戦€佺璁剧疆鍞竴 `source_id`
2. 姣忎釜鍙戦€佺璁剧疆姝ｇ‘ `zone_key`
3. 鍏堥獙璇佸崟璁惧
4. 鍐嶉獙璇佸悓鍖哄煙澶氳澶?5. 鏈€鍚庨獙璇佽法鍖哄煙澶氳澶?
## 7. 鏈娓呯悊璇存槑

宸茬粡鍒犻櫎锛?
1. `LOCAL_BROKER_USAGE.md`

鍒犻櫎鍘熷洜锛?
1. 瀹冪殑鍐呭宸茬粡琚?`toolbox.bat` 鍜?`tools/docs/TOOLBOX_USAGE.md` 瑕嗙洊
2. 淇濈暀瀹冧細閫犳垚鏂囨。鍏ュ彛閲嶅
3. 鐜板湪缁熶竴浠庡伐鍏风鑴氭湰杩涘叆鏇寸洿鎺?
