#pragma once

#include <memory>

class Connection {
public:
    virtual ~Connection() = default;
    virtual void open(bool host) = 0;
    virtual void read(int& value) = 0;
    virtual void write(int value) = 0;
};

// Each conn_*.cpp provides this factory for its own host binary.
std::unique_ptr<Connection> makeConnection();
