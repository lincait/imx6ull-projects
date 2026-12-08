/* Linux 按键输入驱动实验 */
#include <linux/types.h>
#include <linux/kernel.h>
#include <linux/delay.h>
#include <linux/fs.h>       /* struct file_operations、register_chrdev */
#include <linux/string.h>   /* memcpy */
#include <asm/uaccess.h>    /* copy_to_user、copy_from_user */
#include <linux/init.h>
#include <linux/module.h>
#include <linux/errno.h>
#include <linux/gpio.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/of_gpio.h>
#include <linux/semaphore.h>
#include <asm/mach/map.h>
#include <asm/uaccess.h>
#include <asm/io.h>

#define KEY_CNT   1            // 设备号个数
#define KEY_NAME  "key"        // 设备名称

// 定义按键值,自定义的，但是需要和应用程序同步约定好
#define KEY0VALUE 0XF0         // 按键值
#define INVAKEY 0X00           // 无效的按键值

/* key设备结构体 */
struct key_dev{
    dev_t devid;           // 设备号
    struct cdev cdev;      // 字符设备结构体
    struct class *class;   // 设备类
    struct device *device; // 设备
    int major;             // 主设备号
    int minor;             // 次设备号
    struct device_node *nd; // 设备节点
    int key_gpio;           // key 所使用的 GPIO 编号
    atomic_t keyvalue;      // 按键值
};

struct key_dev keydev; // 新建key_dev类型的设备

/*
 * @description : 初始化按键 IO，open 函数打开驱动的时候初始化按键所使用的 GPIO 引脚。
 * @param : 无
 * @return : 无
 */
static int keyio_init(void)
{
    keydev.nd = of_find_node_by_path("/key");   // 获取设备节点
    if (keydev.nd== NULL) 
    {
        return -EINVAL;
    }

    keydev.key_gpio = of_get_named_gpio(keydev.nd ,"key-gpio", 0);  // 获取 gpio 编号
    if (keydev.key_gpio < 0) 
    {
        printk("can't get key0\r\n");
        return -EINVAL;
    }
    printk("key_gpio=%d\r\n", keydev.key_gpio);

    /* 初始化 key 所使用的 IO */
    gpio_request(keydev.key_gpio, "key0"); /* 请求 IO */
    gpio_direction_input(keydev.key_gpio); /* 设置为输入 */
    return 0;
}

/*
 * @description   : 打开设备
 * @param – inode : 传递给驱动的 inode
 * @param - filp  : 设备文件，file 结构体有个叫做 private_data 的成员变量
 *                  一般在 open 的时候将 private_data 指向设备结构体。
 * @return        : 0 成功;其他 失败
 */
static int key_open(struct inode *inode, struct file *flip)
{   
    int ret = 0;

    // 设置私有数据
    // 在.open中记录下打开的设备是哪个。
    // 这里只有一个led，可以直接存入全局变量。多个设备的时候需要先找到设备再存入
    flip->private_data = &keydev;  

    // 初始化按键io
    // 这个案例选择在open的时候初始化，而不是在__init初始化
    ret = keyio_init();
    if(ret < 0) return ret;

    return 0;
}

/*
 * @description : 从设备读取数据
 * @param - filp : 要打开的设备文件(文件描述符)
 * @param - buf : 返回给用户空间的数据缓冲区
 * @param - cnt : 要读取的数据长度
 * @param - offt : 相对于文件首地址的偏移
 * @return : 读取的字节数，如果为负值，表示读取失败
 */
ssize_t key_read(struct file *flip, char __user *buf, size_t cnt, loff_t *offt)
{
    int ret = 0;
    unsigned char value;
    struct key_dev *dev = flip->private_data;

    if(gpio_get_value(dev->key_gpio) == 0)  // 如果按键被按下
    {
        while(!gpio_get_value(dev->key_gpio));  // 等待按键被释放
        atomic_set(&dev->keyvalue, KEY0VALUE);  // 设置值，标记按键被按下了
    }
    else
    {
        atomic_set(&dev->keyvalue, INVAKEY);  // 否则设置为无效的按键值 
    }

    value = atomic_read(&dev->keyvalue);      // 保存按键值
    ret = copy_to_user(buf, &value, sizeof(value));

    return ret;
}

 /* 设备操作函数 */
 static struct file_operations keydev_fops = {
    .owner = THIS_MODULE,
    .open = key_open,
    .read = key_read
 };

/*
 * @description : 驱动入口函数(insmod时执行)
 * @param : 无
 * @return : 无
 */
static int __init key_init(void)
{
    /* 初始化原子变量 */
    atomic_set(&keydev.keyvalue, INVAKEY);

    /* 注册字符设备驱动 */ 
    // (1) 创建设备号 
    if(keydev.major)  // 定义了设备号，直接注册
    {
        keydev.devid = MKDEV(keydev.major, 0);
        register_chrdev_region(keydev.devid, KEY_CNT, KEY_NAME);
    }
    else        // 没有定义设备号，先申请再注册
    {
        alloc_chrdev_region(&keydev.devid, 0, KEY_CNT, KEY_NAME); // 申请设备号
        keydev.major = MAJOR(keydev.devid);   // 获取主设备号
        keydev.minor = MINOR(keydev.devid);   // 获取次设备号
    }
    printk("keydev major=%d,minor=%d\r\n",keydev.major, keydev.minor);

    // (2) 初始化 cdev, 绑定操作函数表
    keydev.cdev.owner = THIS_MODULE;
    cdev_init(&keydev.cdev, &keydev_fops);

    // (3) 添加 cdev 
    cdev_add(&keydev.cdev, keydev.devid, KEY_CNT);

    // (4) 创建类
    keydev.class = class_create(THIS_MODULE, KEY_NAME);

    // (5) 创建设备并加入类
    keydev.device = device_create(keydev.class, NULL, keydev.devid, NULL, KEY_NAME);
    if (IS_ERR(keydev.device)) 
    {
        return PTR_ERR(keydev.device);
    }

    return 0;
}

/*        
 * @description : 驱动出口函数(rmmod时执行)
 * @param : 无
 * @return : 无
 */
static void __exit key_exit(void)
{
    // 注销字符设备驱动
    gpio_free(keydev.key_gpio);
    cdev_del(&keydev.cdev);
    unregister_chrdev_region(keydev.devid, KEY_CNT);
    device_destroy(keydev.class, keydev.devid);
    class_destroy(keydev.class);
}   

// 注册模块出入口
module_init(key_init);
module_exit(key_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("lincait");