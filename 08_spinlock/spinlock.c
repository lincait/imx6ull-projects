/* 通过自旋锁，让同一时间只有一个应用程序能够打开led设备 */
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
#include <asm/mach/map.h>
#include <asm/uaccess.h>
#include <asm/io.h>

#define GPIOLED_CNT   1            // 设备号个数
#define GPIOLED_NAME  "gpioled"    // 设备名称
#define LEDOFF          0            // 关灯
#define LEDON           1            // 开灯

/* gpioled设备结构体 */
struct gpioled_dev{
    dev_t devid;           // 设备号
    struct cdev cdev;      // 字符设备结构体
    struct class *class;   // 设备类
    struct device *device; // 设备
    int major;             // 主设备号
    int minor;             // 次设备号
    struct device_node *nd; // 设备节点
    int led_gpio;           // led 所使用的 GPIO 编号
    int dev_stats;          // 设备状态，0表示设备未使用; 大于0表示设备已经被使用
    spinlock_t lock;         // 自旋锁
};

struct gpioled_dev gpioled; // 新建gpioled_dev类型的设备

/*
 * @description   : 打开设备
 * @param – inode : 传递给驱动的 inode
 * @param - filp  : 设备文件，file 结构体有个叫做 private_data 的成员变量
 *                  一般在 open 的时候将 private_data 指向设备结构体。
 * @return        : 0 成功;其他 失败
 */
static int led_open(struct inode *inode, struct file *flip)
{
    unsigned long flags;

    // 设置私有数据
    // 在.open中记录下打开的设备是哪个。
    // 这里只有一个led，可以直接存入全局变量。多个设备的时候需要先找到设备再存入
    flip->private_data = &gpioled;  

    spin_lock_irqsave(&gpioled.lock, flags);    // 保存中断状态并获取锁（因为要操作被保护的数据dev_stats所以获取锁）
    if(gpioled.dev_stats)   // 如果设备已被使用
    {
        spin_unlock_irqrestore(&gpioled.lock, flags);  // 释放自旋锁并恢复先前的中断状态
        return -EBUSY;
    }

    gpioled.dev_stats++; // 如果设备没有被使用，那么就标记已经被使用（加1）
    spin_unlock_irqrestore(&gpioled.lock, flags); // 解锁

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
ssize_t led_read(struct file *flip, char __user *buf, size_t cnt, loff_t *offt)
{
    return 0;
}

/*
 * @description  : 向设备写数据
 * @param - filp : 设备文件，表示打开的文件描述符
 * @param - buf  : 要写给设备写入的数据
 * @param - cnt  : 要写入的数据长度
 * @param - offt : 相对于文件首地址的偏移
 * @return       : 写入的字节数，如果为负值，表示写入失败
 */
ssize_t led_write(struct file *flip, const char __user *buf, size_t cnt, loff_t *offt)
{
    int retvalue;
    unsigned char databuf[1];
    unsigned char ledstat;
    struct gpioled_dev *dev = flip->private_data;

    // 必须使用该函数，不能直接解引用赋值
    retvalue = copy_from_user(databuf, buf, cnt);   
    if(retvalue < 0)
    {
        printk("kernel write failed!\r\n");
        return -EFAULT;
    }

    ledstat = databuf[0];   // 获取用户需要的led状态
    if(ledstat == LEDON)
    {
        gpio_set_value(dev->led_gpio, 0);   // 开灯
    }
    else if(ledstat == LEDOFF)
    {
        gpio_set_value(dev->led_gpio, 1);   // 关灯
    }

    return 0;
}

/*
 * @description  : 关闭/释放设备
 * @param – filp : 要关闭的设备文件(文件描述符)
 * @return       : 0 成功;其他 失败
 */
int led_release(struct inode *inode, struct file *filp)
{
    unsigned long flags;
    struct gpioled_dev *dev = filp->private_data;

    // 关闭驱动文件（close）的时候将 dev_stats 减 1 
    spin_lock_irqsave(&dev->lock, flags); // 上锁 
    if (dev->dev_stats) 
    {
        dev->dev_stats--;
    }
    spin_unlock_irqrestore(&dev->lock, flags);// 解锁 

    return 0;
}

 /* 设备操作函数 */
 static struct file_operations gpioled_fops = {
    .owner = THIS_MODULE,
    .open = led_open,
    .read = led_read,
    .write = led_write,
    .release = led_release
 };

/*
 * @description : 驱动入口函数(insmod时执行)
 * @param : 无
 * @return : 无
 */
static int __init led_init(void)
{
    int ret = 0;

    /* 初始化自旋锁 */
    spin_lock_init(&gpioled.lock);

    /* 设置led所使用的gpio */
    // 1、获取设备节点：gpioled
    gpioled.nd = of_find_node_by_path("/gpioled");
    if(gpioled.nd == NULL)
    {
        printk("alphaled node can not found!\r\n");
        return -EINVAL;
    }
    else
    {
        printk("alphaled node has been found!\r\n");
    }

    // 2、获取设备树中的 gpio 属性，得到 LED 所使用的 gpio 编号
    gpioled.led_gpio = of_get_named_gpio(gpioled.nd, "led-gpio", 0);
    if(gpioled.led_gpio < 0) 
    {
        printk("can't get led-gpio");
        return -EINVAL;
    }
    else 
    {
        printk("led-gpio num = %d\r\n", gpioled.led_gpio);
    }

    // 3、设置 GPIO1_IO03 为输出，并且输出高电平，默认关闭 LED 灯
    ret = gpio_direction_output(gpioled.led_gpio, 1);
    if(ret < 0)
    {
        printk("can't set gpio!\r\n");
    }

    /* 注册字符设备驱动 */ 
    // (1) 创建设备号 
    if(gpioled.major)  // 定义了设备号，直接注册
    {
        gpioled.devid = MKDEV(gpioled.major, 0);
        register_chrdev_region(gpioled.devid, GPIOLED_CNT, GPIOLED_NAME);
    }
    else        // 没有定义设备号，先申请再注册
    {
        alloc_chrdev_region(&gpioled.devid, 0, GPIOLED_CNT, GPIOLED_NAME); // 申请设备号
        gpioled.major = MAJOR(gpioled.devid);   // 获取主设备号
        gpioled.minor = MINOR(gpioled.devid);   // 获取次设备号
    }
    printk("gpioled major=%d,minor=%d\r\n",gpioled.major, gpioled.minor);

    // (2) 初始化 cdev, 绑定操作函数表
    gpioled.cdev.owner = THIS_MODULE;
    cdev_init(&gpioled.cdev, &gpioled_fops);

    // (3) 添加 cdev 
    cdev_add(&gpioled.cdev, gpioled.devid, GPIOLED_CNT);

    // (4) 创建类
    gpioled.class = class_create(THIS_MODULE, GPIOLED_NAME);

    // (5) 创建设备并加入类
    gpioled.device = device_create(gpioled.class, NULL, gpioled.devid, NULL, GPIOLED_NAME);
    if (IS_ERR(gpioled.device)) 
    {
        return PTR_ERR(gpioled.device);
    }

    return 0;
}

/*        
 * @description : 驱动出口函数(rmmod时执行)
 * @param : 无
 * @return : 无
 */
static void __exit led_exit(void)
{
    // 注销字符设备驱动
    cdev_del(&gpioled.cdev);
    unregister_chrdev_region(gpioled.devid, GPIOLED_CNT);
    device_destroy(gpioled.class, gpioled.devid);
    class_destroy(gpioled.class);
}   

// 注册模块出入口
module_init(led_init);
module_exit(led_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("lincait");