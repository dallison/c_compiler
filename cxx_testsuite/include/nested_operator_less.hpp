struct Index {
  struct Key {
    int value;
    bool operator<(const Key& other) const {
      return value < other.value;
    }
  };
};
