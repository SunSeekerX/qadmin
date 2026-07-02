package types

import (
	"database/sql/driver"
	"encoding/json"
	"fmt"
	"strconv"
)

// JSON 辅助类型，用于 GORM 的 JSON 列
type JSONMap map[string]interface{}

func (j *JSONMap) Scan(value interface{}) error {
	if value == nil {
		*j = nil
		return nil
	}
	bytes, ok := value.([]byte)
	if !ok {
		s, ok := value.(string)
		if !ok {
			return nil
		}
		bytes = []byte(s)
	}
	return json.Unmarshal(bytes, j)
}

func (j JSONMap) Value() (driver.Value, error) {
	if j == nil {
		return nil, nil
	}
	return json.Marshal(j)
}

type JSONArray []interface{}

func (j JSONArray) MarshalJSON() ([]byte, error) {
	if j == nil {
		return []byte("null"), nil
	}
	return json.Marshal([]interface{}(j))
}

func (j *JSONArray) Scan(value interface{}) error {
	if value == nil {
		*j = nil
		return nil
	}
	bytes, ok := value.([]byte)
	if !ok {
		s, ok := value.(string)
		if !ok {
			return nil
		}
		bytes = []byte(s)
	}
	return json.Unmarshal(bytes, j)
}

func (j JSONArray) Value() (driver.Value, error) {
	if j == nil {
		return nil, nil
	}
	return json.Marshal(j)
}

// IntArray 用于 JSON int 数组列
type IntArray []int

func (a *IntArray) Scan(value interface{}) error {
	if value == nil {
		*a = nil
		return nil
	}
	bytes, ok := value.([]byte)
	if !ok {
		s, ok := value.(string)
		if !ok {
			return nil
		}
		bytes = []byte(s)
	}
	return json.Unmarshal(bytes, a)
}

func (a IntArray) Value() (driver.Value, error) {
	if a == nil {
		return nil, nil
	}
	return json.Marshal(a)
}

// Uint16Slice 用于 JSON uint16 数组列（TLS 指纹配置等）
type Uint16Slice []uint16

func (a *Uint16Slice) Scan(value interface{}) error {
	if value == nil {
		*a = nil
		return nil
	}
	bytes, ok := value.([]byte)
	if !ok {
		s, ok := value.(string)
		if !ok {
			return nil
		}
		bytes = []byte(s)
	}
	return json.Unmarshal(bytes, a)
}

func (a Uint16Slice) Value() (driver.Value, error) {
	if a == nil {
		return nil, nil
	}
	return json.Marshal(a)
}

// StringArray 用于 simple_array 类型列
type StringArray []string

func (s *StringArray) Scan(value interface{}) error {
	if value == nil {
		*s = nil
		return nil
	}
	bytes, ok := value.([]byte)
	if !ok {
		str, ok := value.(string)
		if !ok {
			return nil
		}
		bytes = []byte(str)
	}
	return json.Unmarshal(bytes, s)
}

func (s StringArray) Value() (driver.Value, error) {
	if s == nil {
		return nil, nil
	}
	return json.Marshal(s)
}

// BigIntStr 是 int64 类型但 JSON 序列化为 string（对齐 TypeORM bigint 行为）
type BigIntStr int64

func (b BigIntStr) MarshalJSON() ([]byte, error) {
	return json.Marshal(strconv.FormatInt(int64(b), 10))
}

func (b *BigIntStr) UnmarshalJSON(data []byte) error {
	var s string
	if err := json.Unmarshal(data, &s); err == nil {
		v, err := strconv.ParseInt(s, 10, 64)
		if err != nil {
			return err
		}
		*b = BigIntStr(v)
		return nil
	}
	var n int64
	if err := json.Unmarshal(data, &n); err != nil {
		return err
	}
	*b = BigIntStr(n)
	return nil
}

// DecimalStr 是 string 类型，JSON 序列化为 string（对齐 TypeORM decimal 行为）
// GORM 扫描 decimal/numeric 列时直接存为字符串，无需 shopspring/decimal 依赖
type DecimalStr string

func (d DecimalStr) MarshalJSON() ([]byte, error) {
	return json.Marshal(string(d))
}

func (d *DecimalStr) UnmarshalJSON(data []byte) error {
	var s string
	if err := json.Unmarshal(data, &s); err == nil {
		*d = DecimalStr(s)
		return nil
	}
	// 兼容数字类型输入
	var f float64
	if err := json.Unmarshal(data, &f); err != nil {
		return err
	}
	*d = DecimalStr(fmt.Sprintf("%g", f))
	return nil
}

func (d *DecimalStr) Scan(value interface{}) error {
	if value == nil {
		*d = ""
		return nil
	}
	switch v := value.(type) {
	case []byte:
		*d = DecimalStr(v)
	case string:
		*d = DecimalStr(v)
	default:
		*d = DecimalStr(fmt.Sprintf("%v", v))
	}
	return nil
}

func (d DecimalStr) Value() (driver.Value, error) {
	if d == "" {
		return nil, nil
	}
	return string(d), nil
}

// Float64 将 DecimalStr 解析为 float64，解析失败返回 0
func (d DecimalStr) Float64() float64 {
	v, _ := strconv.ParseFloat(string(d), 64)
	return v
}

// DecimalStrFromFloat 从 float64 创建 DecimalStr
func DecimalStrFromFloat(f float64) DecimalStr {
	return DecimalStr(strconv.FormatFloat(f, 'f', -1, 64))
}

// Float64Str 是 float64 类型但 JSON 序列化为 string（对齐 TypeORM decimal 行为）
// 适用于需要参与算术运算但 JSON 输出需要字符串的 decimal 列
type Float64Str float64

func (f Float64Str) MarshalJSON() ([]byte, error) {
	return json.Marshal(strconv.FormatFloat(float64(f), 'f', -1, 64))
}

func (f *Float64Str) UnmarshalJSON(data []byte) error {
	var s string
	if err := json.Unmarshal(data, &s); err == nil {
		v, err := strconv.ParseFloat(s, 64)
		if err != nil {
			return err
		}
		*f = Float64Str(v)
		return nil
	}
	var n float64
	if err := json.Unmarshal(data, &n); err != nil {
		return err
	}
	*f = Float64Str(n)
	return nil
}

// FlexInt 底层 int，JSON 反序列化兼容 number 和 string（如 74 或 "74"）
type FlexInt int

func (fi FlexInt) MarshalJSON() ([]byte, error) {
	return json.Marshal(int(fi))
}

func (fi *FlexInt) UnmarshalJSON(data []byte) error {
	var n int
	if err := json.Unmarshal(data, &n); err == nil {
		*fi = FlexInt(n)
		return nil
	}
	var s string
	if err := json.Unmarshal(data, &s); err != nil {
		return err
	}
	v, err := strconv.Atoi(s)
	if err != nil {
		return err
	}
	*fi = FlexInt(v)
	return nil
}

func (fi *FlexInt) Scan(value interface{}) error {
	if value == nil {
		*fi = 0
		return nil
	}
	switch v := value.(type) {
	case int64:
		*fi = FlexInt(v)
	case []byte:
		n, _ := strconv.Atoi(string(v))
		*fi = FlexInt(n)
	case string:
		n, _ := strconv.Atoi(v)
		*fi = FlexInt(n)
	}
	return nil
}

func (fi FlexInt) Value() (driver.Value, error) {
	return int64(fi), nil
}

// FlexString 底层 string，JSON 反序列化兼容 string 和 number（如 "1" 或 1）
type FlexString string

func (fs FlexString) MarshalJSON() ([]byte, error) {
	return json.Marshal(string(fs))
}

func (fs *FlexString) UnmarshalJSON(data []byte) error {
	var s string
	if err := json.Unmarshal(data, &s); err == nil {
		*fs = FlexString(s)
		return nil
	}
	var n json.Number
	if err := json.Unmarshal(data, &n); err != nil {
		return err
	}
	*fs = FlexString(n.String())
	return nil
}

func (fs *FlexString) Scan(value interface{}) error {
	if value == nil {
		*fs = ""
		return nil
	}
	switch v := value.(type) {
	case []byte:
		*fs = FlexString(v)
	case string:
		*fs = FlexString(v)
	default:
		*fs = FlexString(fmt.Sprintf("%v", v))
	}
	return nil
}

func (fs FlexString) Value() (driver.Value, error) {
	return string(fs), nil
}
