#ifndef APPVERSION_H
#define APPVERSION_H

// CMake 构建时默认把当前 git 提交的短哈希写入 ISHELL_VERSION；发布打包
// 可通过 -DISHELL_VERSION 覆盖。qmake 或手工编译没有该宏时回退到这里。
#ifndef ISHELL_VERSION
#define ISHELL_VERSION "1.0"
#endif

#endif  // APPVERSION_H
