### 1 `GET /get_all_keys`

#### 作用  
列出全部对象 key。

#### curl

```bash
curl "http://127.0.0.1:8000/get_all_keys?key=key_a"
```
##### 请求参数

| 参数名 | 类型     | 必填 | 描述     |
|-----|--------|----|--------|
| key_a | String | 是  | 要查询的键名 |

#### 成功示例

text/plain:

```text
<key_1>
<key_2>
```

**解释**

| 内容 | 含义 | 来源 |
|---|---|---|
| 每行一个 key | 返回 `GetAllKeysForAdmin()` 给出的 key 列表；每行一个，末尾带换行；如果列表为空则 body 也可能为空 | `GetAllKeysForAdmin()` 结果逐行拼接 |

#### 错误示例

application/json; charset=utf-8:

```json
{
  "success": false,
  "error_message": "service plane is not active"
}
```

**解释**

| 字段 | 含义 | 来源 |
|---|---|---|
| `success` | 请求是否成功；这里固定为 `false` | `SetServiceUnavailable()` 统一错误结构 |
| `error_message` | 错误消息；表示当前 service plane 未激活 | `SetServiceUnavailable()` 固定返回文本 |
