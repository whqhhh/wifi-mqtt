# 浜戠鐪熷疄妯″瀷鎺ュ叆涓?ESP32-S3 鍔犻€熻鏄?
閫傜敤宸ョ▼锛歚D:\esp-code\BLE-WIFI`

鏇存柊鏃堕棿锛?026-04-10

## 1. 褰撳墠杩欎竴姝ュ仛浜嗕粈涔?
鏈琛ュ厖鐨勬槸鈥滀簯绔ā鍨嬪寮烘帴鍙ｅ眰鈥濓紝涓嶆槸鐩存帴鎶婂ぇ妯″瀷濉炶繘 ESP32-S3銆?
褰撳墠宸ョ▼鏂板浜嗕互涓嬭兘鍔涳細

1. `tools/cloud_model_bridge.py`
   - 浣滀负浜戠妯″瀷妗ユ帴妯″潡
   - 涓嶆浛鎹㈢幇鏈夎鍒欏紩鎿?   - 鍦ㄨ鍒欏鏍镐箣鍚庯紝杩藉姞涓€灞傚彲寮€鍏崇殑妯″瀷澶嶆牳

2. `tools/cloud_event_consumer.py`
   - 鍦ㄤ簨浠跺叆搴撴椂锛岄澶栨墽琛屼竴娆″彲閫夋ā鍨嬪鏍?   - 灏嗘ā鍨嬭緭鍑轰竴骞跺啓鍏?`cloud_event.db`

3. `tools/cloud_event_api.py`
   - 宸叉妸妯″瀷澶嶆牳瀛楁鏆撮湶缁欐湰鍦?API

4. `tools/query_cloud_events.py`
   - 宸插彲鍦ㄥ懡浠よ鐪嬪埌 `model_assessment`

## 2. 涓轰粈涔堝厛鍋氫簯绔ā鍨嬶紝鑰屼笉鏄厛鍋?ESP32-S3 澶фā鍨?
鍘熷洜寰堢洿鎺ワ細

1. ESP32-S3 閫傚悎杞婚噺妯″瀷锛屼笉閫傚悎閮ㄧ讲鐪熸鐨勫ぇ璇█妯″瀷
2. 褰撳墠椤圭洰宸茬粡鏈夌ǔ瀹氱殑鈥滅渚у揩鍒?+ 浜戠澶嶆牳 + 缃戦〉灞曠ず鈥濋摼璺?3. 鍏堟妸浜戠妯″瀷鎻掑彛鍋氬ソ锛屽悗闈㈡帴鐪熷疄妯″瀷鎴愭湰鏈€浣?4. 杩欐牱涓嶄細鐮村潖鐜板湪宸茬粡楠岃瘉杩囩殑鎺ユ敹绔富閾捐矾

## 3. 杩欏拰 ESP32-S3 鍔犻€熸槸浠€涔堝叧绯?
瑕佸尯鍒嗕袱浠朵簨锛?
### 3.1 浜戠鐪熷疄妯″瀷

杩欎竴鏉＄嚎鏄細

`鎺ユ敹绔笂鎶?-> 浜戠瑙勫垯澶嶆牳 -> 浜戠妯″瀷澶嶆牳 -> 缃戦〉灞曠ず`

杩欓噷鐨勨€滄ā鍨嬧€濊繍琛屽湪浜戠鐢佃剳鎴栨湇鍔″櫒锛屼笉浣跨敤 ESP32-S3 鍔犻€熴€?
### 3.2 绔晶杞婚噺妯″瀷

杩欎竴鏉＄嚎鎵嶅拰 ESP32-S3 鏈夌洿鎺ュ叧绯伙細

`ESP32-S3 鏈湴閲囨牱 -> 杞婚噺妯″瀷鎺ㄧ悊 -> 椋庨櫓璇勫垎 -> 鏈湴/涓婁簯`

杩欎竴鏉℃湭鏉ュ彲浠ヨ€冭檻鎺ュ叆锛?
1. `esp-dl`
2. `esp-nn`
3. TensorFlow Lite Micro

閫傚悎鍋氱殑浜嬫儏锛?
1. 杞婚噺浜屽垎绫诲紓甯告娴?2. 闂ㄧ+娓╂箍搴︿笂涓嬫枃鍒嗙被
3. 灏忕獥鍙ｈ秼鍔胯瘑鍒?4. 鏇寸ǔ鍋ョ殑绔晶椋庨櫓璇勫垎

涓嶉€傚悎鍋氱殑浜嬫儏锛?
1. 閮ㄧ讲鐪熸鐨勫ぇ璇█妯″瀷
2. 鍋氬鏉傜殑鑷劧璇█瑙ｉ噴鐢熸垚
3. 鎵挎媴璺ㄥ尯鍩熷璁惧闀挎椂闂寸獥鍒嗘瀽

## 4. 褰撳墠宸叉敮鎸佺殑妯″瀷妯″紡

鐢辩幆澧冨彉閲忔帶鍒讹細

1. 鍏抽棴妯″瀷澧炲己
   - `BLE_WIFI_LLM_ENABLE=0`

2. `mock` 婕旂ず妯″紡
   - `BLE_WIFI_LLM_ENABLE=1`
   - `BLE_WIFI_LLM_MODE=mock`

3. `openai_compatible` 鐪熷疄鎺ュ彛妯″紡
   - `BLE_WIFI_LLM_ENABLE=1`
   - `BLE_WIFI_LLM_MODE=openai_compatible`
   - `BLE_WIFI_LLM_BASE_URL=...`
   - `BLE_WIFI_LLM_API_KEY=...`
   - `BLE_WIFI_LLM_MODEL=...`

## 5. 濡備綍楠岃瘉褰撳墠鏂板鑳藉姏

### 5.1 婕旂ず妯″紡楠岃瘉

鍦ㄨ繍琛屼簯绔伐鍏风殑缁堢閲屽厛璁剧疆锛?
```powershell
$env:BLE_WIFI_LLM_ENABLE="1"
$env:BLE_WIFI_LLM_MODE="mock"
```

鐒跺悗鍚姩锛?
```powershell
D:\esp-code\BLE-WIFI\tools\launchers\internal\cloud\start_cloud_tools.bat
```

鍐嶆煡璇㈡暟鎹簱锛?
```powershell
D:\espressif\Espressif\python_env\idf5.3_py3.11_env\Scripts\python.exe D:\esp-code\BLE-WIFI\tools\query_cloud_events.py --limit 10
```

濡傛灉 `model` 鍒椾笉鍐嶆槸 `--`锛岃鏄庢ā鍨嬫ˉ鎺ュ眰宸茬粡鍦ㄥ伐浣溿€?
### 5.2 鐪熷疄鎺ュ彛妯″紡楠岃瘉

鍏堣缃細

```powershell
$env:BLE_WIFI_LLM_ENABLE="1"
$env:BLE_WIFI_LLM_MODE="openai_compatible"
$env:BLE_WIFI_LLM_BASE_URL="浣犵殑妯″瀷鏈嶅姟鍦板潃"
$env:BLE_WIFI_LLM_API_KEY="浣犵殑瀵嗛挜"
$env:BLE_WIFI_LLM_MODEL="浣犵殑妯″瀷鍚?
```

鐒跺悗閲嶅惎浜戠宸ュ叿锛屽啀瑙傚療锛?
1. 鏁版嵁搴撲腑鐨?`model_status`
2. API 杩斿洖鐨?`model_reason`
3. API 杩斿洖鐨?`model_action`

## 6. 涓嬩竴姝ョ湡姝ｉ渶瑕佸仛浠€涔?
寤鸿椤哄簭濡備笅锛?
1. 鍏堟妸缃戦〉绔帴涓?`model_assessment / model_reason / model_action`
2. 鍐嶆帴鍏ョ湡瀹炰簯绔ā鍨嬫帴鍙?3. 瀹屾垚妯″瀷杈撳嚭鐨勪腑鏂囧寲銆侀鏍肩害鏉熷拰瀹夊叏鍏滃簳
4. 鏈€鍚庡啀鍗曠嫭鎺ㄨ繘 ESP32-S3 绔晶杞婚噺妯″瀷鎺ュ叆

## 7. 鍏充簬 ESP32-S3 鍔犻€熺殑缁撹

缁撹鏄細

1. 浼氱敤锛屼絾涓嶆槸杩欎竴姝ョ洿鎺ョ敤
2. 杩欎竴姝ヤ紭鍏堝仛浜戠妯″瀷澧炲己锛屽厛鎶婂伐绋嬫灦鏋勬墦閫?3. 鐪熸鍒╃敤 ESP32-S3 AI 鍔犻€熺殑闃舵锛屽簲鏀惧湪鈥滅渚ц交閲忔ā鍨嬫浛鎹?澧炲己褰撳墠瑙勫垯妫€娴嬪櫒鈥濋偅涓€姝?

