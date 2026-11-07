// Copyright 2026 Grancypher. All rights reserved.
//
// 树外编译垫片：base::Value / base::Value::Dict / base::Value::List。
//
// 这个垫片的目标不是"能编译"，而是**语义对齐**——因为 app_settings 的
// 磁盘契约完全建立在 Value 的行为上，行为一旦不同，单测通过也说明不了问题。
// 因此刻意复刻了 Chromium 的这几条真实语义：
//
//   1. Dict 是**按键排序**的 map（std::map），不是插入序。序列化输出天然有序。
//   2. INT 与 DOUBLE 是两种不同类型。JSON 里写 `3` 读回来是 INT，写 `3.0`
//      读回来是 DOUBLE。FindInt 只认 INT，FindDouble 只认 DOUBLE，互不兜底。
//      （app_settings 的 ReadInt 正是靠这个差异做降级，垫片必须严格。）
//   3. Value 是值语义、深拷贝。Clone() 与拷贝构造都产生独立副本。
//   4. NONE 序列化成 null。
//
// 与真实实现**不保证一致**的地方（已知差异，写在这里以免误判）：
//   * 没有 64 位整型（Chromium 用 double 承载超出 int32 的整数）。
//   * 没有 memory 估算 / 迭代器失效细节 / 内部排序优化。
//   * 越界或类型不符时返回空，不 CHECK 崩溃。

#ifndef GC_SHIM_BASE_VALUES_H_
#define GC_SHIM_BASE_VALUES_H_

#include <cstddef>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace base {

class Value;
class DictValue;
class ListValue;

// ---------------------------------------------------------------------------
// Value
// ---------------------------------------------------------------------------

class Value {
 public:
  using Dict = DictValue;
  using List = ListValue;

  enum class Type { NONE, BOOL, INT, DOUBLE, STRING, DICT, LIST };

  Value();
  Value(std::nullptr_t);
  explicit Value(bool value);
  explicit Value(int value);
  explicit Value(double value);
  explicit Value(const char* value);
  explicit Value(std::string value);
  explicit Value(std::string_view value);
  explicit Value(Dict dict);
  explicit Value(List list);

  Value(const Value& other);
  Value(Value&& other) noexcept;
  Value& operator=(const Value& other);
  Value& operator=(Value&& other) noexcept;
  ~Value();

  Type type() const { return type_; }
  bool is_none() const { return type_ == Type::NONE; }
  bool is_bool() const { return type_ == Type::BOOL; }
  bool is_int() const { return type_ == Type::INT; }
  bool is_double() const { return type_ == Type::DOUBLE; }
  bool is_string() const { return type_ == Type::STRING; }
  bool is_dict() const { return type_ == Type::DICT; }
  bool is_list() const { return type_ == Type::LIST; }

  // 类型不符时返回中性值（Chromium 在 debug 下会 CHECK，这里不崩）。
  bool GetBool() const { return type_ == Type::BOOL ? bool_ : false; }
  int GetInt() const { return type_ == Type::INT ? int_ : 0; }
  double GetDouble() const {
    if (type_ == Type::DOUBLE) {
      return double_;
    }
    return type_ == Type::INT ? static_cast<double>(int_) : 0.0;
  }
  const std::string& GetString() const;
  const DictValue& GetDict() const;
  DictValue& GetDict();
  const ListValue& GetList() const;
  ListValue& GetList();

  Value Clone() const;

 private:
  void Destroy();

  Type type_ = Type::NONE;
  bool bool_ = false;
  int int_ = 0;
  double double_ = 0.0;
  std::string string_;
  // 用指针而不是值，是为了让 Value 可以只前向声明 Dict/List。
  std::unique_ptr<DictValue> dict_;
  std::unique_ptr<ListValue> list_;
};

// ---------------------------------------------------------------------------
// DictValue
// ---------------------------------------------------------------------------

class DictValue {
 public:
  using Storage = std::map<std::string, Value, std::less<>>;

  DictValue() = default;
  DictValue(const DictValue& other);
  DictValue(DictValue&&) noexcept = default;
  DictValue& operator=(const DictValue& other);
  DictValue& operator=(DictValue&&) noexcept = default;
  ~DictValue();

  // 单一模板入口：Value 的构造函数会把各种标量/容器转成 Value。
  // 这样 d.Set("K", std::string)、d.Set("K", true)、d.Set("K", std::move(list))
  // 全部走同一条路，不需要维护一长串重载。
  template <typename T>
  void Set(std::string_view key, T&& value) {
    storage_[std::string(key)] = Value(std::forward<T>(value));
  }

  // 显式删除插入 None 的版本：Chromium 里 Set(key, Value()) 写的就是 null，
  // 所以不能删。这里保留，只做类型检查用的辅助。

  const Value* Find(std::string_view key) const {
    auto it = storage_.find(key);
    return it == storage_.end() ? nullptr : &it->second;
  }
  Value* Find(std::string_view key) {
    auto it = storage_.find(key);
    return it == storage_.end() ? nullptr : &it->second;
  }

  const std::string* FindString(std::string_view key) const {
    const Value* v = Find(key);
    return (v && v->is_string()) ? &v->GetString() : nullptr;
  }
  std::optional<bool> FindBool(std::string_view key) const {
    const Value* v = Find(key);
    if (!v || !v->is_bool()) {
      return std::nullopt;
    }
    return v->GetBool();
  }
  // 只认 INT。JSON 里的 3.0 读回来是 DOUBLE，这里必须返回空——app_settings
  // 的 ReadInt 依赖这一点才能走到 FindDouble 的降级分支。
  std::optional<int> FindInt(std::string_view key) const {
    const Value* v = Find(key);
    if (!v || !v->is_int()) {
      return std::nullopt;
    }
    return v->GetInt();
  }
  std::optional<double> FindDouble(std::string_view key) const {
    const Value* v = Find(key);
    if (!v || !v->is_double()) {
      return std::nullopt;
    }
    return v->GetDouble();
  }
  const ListValue* FindList(std::string_view key) const;
  const DictValue* FindDict(std::string_view key) const;

  bool contains(std::string_view key) const {
    return storage_.find(key) != storage_.end();
  }
  // 与 Chromium base::Value::Dict::Remove 同签名：删掉返回 true。
  bool Remove(std::string_view key) {
    return storage_.erase(std::string(key)) > 0;
  }
  size_t size() const { return storage_.size(); }
  bool empty() const { return storage_.empty(); }
  void clear() { storage_.clear(); }

  Storage::const_iterator begin() const { return storage_.begin(); }
  Storage::const_iterator end() const { return storage_.end(); }
  Storage::iterator begin() { return storage_.begin(); }
  Storage::iterator end() { return storage_.end(); }

  DictValue Clone() const { return DictValue(*this); }

 private:
  Storage storage_;
};

// ---------------------------------------------------------------------------
// ListValue
// ---------------------------------------------------------------------------

class ListValue {
 public:
  using Storage = std::vector<Value>;

  ListValue() = default;
  ListValue(const ListValue& other);
  ListValue(ListValue&&) noexcept = default;
  ListValue& operator=(const ListValue& other);
  ListValue& operator=(ListValue&&) noexcept = default;
  ~ListValue();

  template <typename T>
  void Append(T&& value) {
    storage_.push_back(Value(std::forward<T>(value)));
  }

  size_t size() const { return storage_.size(); }
  bool empty() const { return storage_.empty(); }
  void clear() { storage_.clear(); }

  const Value& operator[](size_t index) const { return storage_[index]; }
  Value& operator[](size_t index) { return storage_[index]; }

  Storage::const_iterator begin() const { return storage_.begin(); }
  Storage::const_iterator end() const { return storage_.end(); }
  Storage::iterator begin() { return storage_.begin(); }
  Storage::iterator end() { return storage_.end(); }

  ListValue Clone() const { return ListValue(*this); }

 private:
  Storage storage_;
};

// ---------------------------------------------------------------------------
// 迟到的内联实现（此时 DictValue / ListValue 已完整）
// ---------------------------------------------------------------------------

inline Value::Value() = default;
inline Value::Value(std::nullptr_t) : type_(Type::NONE) {}
inline Value::Value(bool value) : type_(Type::BOOL), bool_(value) {}
inline Value::Value(int value) : type_(Type::INT), int_(value) {}
inline Value::Value(double value) : type_(Type::DOUBLE), double_(value) {}
inline Value::Value(const char* value)
    : type_(Type::STRING), string_(value ? value : "") {}
inline Value::Value(std::string value)
    : type_(Type::STRING), string_(std::move(value)) {}
inline Value::Value(std::string_view value)
    : type_(Type::STRING), string_(value) {}
inline Value::Value(Dict dict)
    : type_(Type::DICT), dict_(std::make_unique<DictValue>(std::move(dict))) {}
inline Value::Value(List list)
    : type_(Type::LIST), list_(std::make_unique<ListValue>(std::move(list))) {}

inline Value::Value(const Value& other)
    : type_(other.type_),
      bool_(other.bool_),
      int_(other.int_),
      double_(other.double_),
      string_(other.string_) {
  if (other.dict_) {
    dict_ = std::make_unique<DictValue>(*other.dict_);
  }
  if (other.list_) {
    list_ = std::make_unique<ListValue>(*other.list_);
  }
}

inline Value::Value(Value&& other) noexcept = default;

inline Value& Value::operator=(const Value& other) {
  if (this != &other) {
    Value copy(other);
    *this = std::move(copy);
  }
  return *this;
}

inline Value& Value::operator=(Value&& other) noexcept = default;
inline Value::~Value() = default;

inline const std::string& Value::GetString() const {
  static const std::string kEmpty;
  return type_ == Type::STRING ? string_ : kEmpty;
}

inline const DictValue& Value::GetDict() const {
  static const DictValue kEmpty;
  return dict_ ? *dict_ : kEmpty;
}
inline DictValue& Value::GetDict() {
  if (!dict_) {
    dict_ = std::make_unique<DictValue>();
  }
  return *dict_;
}
inline const ListValue& Value::GetList() const {
  static const ListValue kEmpty;
  return list_ ? *list_ : kEmpty;
}
inline ListValue& Value::GetList() {
  if (!list_) {
    list_ = std::make_unique<ListValue>();
  }
  return *list_;
}

inline Value Value::Clone() const { return Value(*this); }

inline DictValue::DictValue(const DictValue& other) : storage_(other.storage_) {}
inline DictValue& DictValue::operator=(const DictValue& other) {
  storage_ = other.storage_;
  return *this;
}
inline DictValue::~DictValue() = default;

inline const ListValue* DictValue::FindList(std::string_view key) const {
  const Value* v = Find(key);
  return (v && v->is_list()) ? &v->GetList() : nullptr;
}
inline const DictValue* DictValue::FindDict(std::string_view key) const {
  const Value* v = Find(key);
  return (v && v->is_dict()) ? &v->GetDict() : nullptr;
}

inline ListValue::ListValue(const ListValue& other) : storage_(other.storage_) {}
inline ListValue& ListValue::operator=(const ListValue& other) {
  storage_ = other.storage_;
  return *this;
}
inline ListValue::~ListValue() = default;

}  // namespace base

#endif  // GC_SHIM_BASE_VALUES_H_
