/* 设备树led驱动 */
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
#include <asm/mach/map.h>
#include <asm/uaccess.h>
#include <asm/io.h>

#define NEWCHRLED_CNT   1            // 设备号个数
#define NEWCHRLED_NAME  "dtsled"     // 设备名称
#define LEDOFF 0                     // 关灯
#define LEDON  1                     // 开灯

/* 映射后的寄存器虚拟地址指针 */
static void __iomem *IMX6U_CCM_CCGR1;
static void __iomem *SW_MUX_GPIO1_IO03;
static void __iomem *SW_PAD_GPIO1_IO03;
static void __iomem *GPIO1_DR;
static void __iomem *GPIO1_GDIR;

/* dtsled设备结构体 */
struct dtsled_dev{
    dev_t devid;           // 设备号
    struct cdev cdev;      // 字符设备结构体
    struct class *class;   // 设备类
    struct device *device; // 设备
    int major;             // 主设备号
    int minor;             // 次设备号
    struct device_node *nd; // 设备节点
};

struct dtsled_dev dtsled; // 新建dtsled_dev类型的设备

/*
 * @description : LED 打开/关闭
 * @param - sta : LEDON(0) 打开 LED，LEDOFF(1) 关闭 LED
 * @return      : 无
 */
void led_switch(u8 sta)
{
    u32 val = 0;

    if(sta == LEDON)
    {
        val = readl(GPIO1_DR);
        val &= ~(1 << 3);
        writel(val, GPIO1_DR);
    }
    else if(sta == LEDOFF)
    {
        val = readl(GPIO1_DR);
        val |= (1 << 3);
        writel(val, GPIO1_DR);
    }
}

/*
 * @description   : 打开设备
 * @param – inode : 传递给驱动的 inode
 * @param - filp  : 设备文件，file 结构体有个叫做 private_data 的成员变量
 *                  一般在 open 的时候将 private_data 指向设备结构体。
 * @return        : 0 成功;其他 失败
 */
static int led_open(struct inode *inode, struct file *flip)
{
    // 设置私有数据
    // 在.open中记录下打开的设备是哪个。
    // 这里只有一个led，可以直接存入全局变量。多个设备的时候需要先找到设备再存入
    flip->private_data = &dtsled;  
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
        led_switch(LEDON);
    }
    else if(ledstat == LEDOFF)
    {
        led_switch(LEDOFF);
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
    return 0;
}

 /* 设备操作函数 */
 static struct file_operations dtsled_fops = {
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
    u32 val = 0;
    int ret;
    u32 regdata[14];
    const char *str;
    struct property *proper;

    /* 获取设备树中的属性数据 */
    // 1、获取设备节点：alphaled
    dtsled.nd = of_find_node_by_path("/alphaled");
    if(dtsled.nd == NULL)
    {
        printk("alphaled node can not found!\r\n");
        return -EINVAL;
    }
    else
    {
        printk("alphaled node has been found!\r\n");
    }

    // 2、获取 compatible 属性内容
    proper = of_find_property(dtsled.nd, "compatible", NULL);
    if(proper == NULL) 
    {
        printk("compatible property find failed\r\n");
    }
    else 
    {
        printk("compatible = %s\r\n", (char*)proper->value);
    }

    // 3、获取 status 属性内容
    ret = of_property_read_string(dtsled.nd, "status", &str);
    if(ret < 0)
    {
        printk("status read failed!\r\n");
    } 
    else 
    {
        printk("status = %s\r\n",str);
    }

    // 4、获取 reg 属性内容
    ret = of_property_read_u32_array(dtsled.nd, "reg", regdata, 10);
    if(ret < 0) 
    {
        printk("reg property read failed!\r\n");
    } 
    else 
    {
        u8 i = 0;
        printk("reg data:\r\n");
        for(i = 0; i < 10; i++)
            printk("%#X ", regdata[i]);
        printk("\r\n");
    }

    /* 初始化 LED */
    // 1、寄存器地址映射
    // 取出设备树里指定设备的 reg 地址段并建立映射
    IMX6U_CCM_CCGR1 = of_iomap(dtsled.nd, 0);
    SW_MUX_GPIO1_IO03 = of_iomap(dtsled.nd, 1);
    SW_PAD_GPIO1_IO03 = of_iomap(dtsled.nd, 2);
    GPIO1_DR = of_iomap(dtsled.nd, 3);
    GPIO1_GDIR = of_iomap(dtsled.nd, 4);

    // 2、使能 GPIO1 时钟
    val = readl(IMX6U_CCM_CCGR1);
    val &= ~(3 << 26); // 清除以前的设置
    val |= (3 << 26);  // 设置新值 
    writel(val, IMX6U_CCM_CCGR1);

    // 3、设置 GPIO1_IO03 的复用功能，将其复用为GPIO1_IO03，最后设置 IO 属性。
    writel(5, SW_MUX_GPIO1_IO03);
    writel(0x10B0, SW_PAD_GPIO1_IO03);

    // 4、设置 GPIO1_IO03 为输出功能
    val = readl(GPIO1_GDIR);
    val &= ~(1 << 3); // 清除以前的设置
    val |= (1 << 3);  // 设置为输出
    writel(val, GPIO1_GDIR);

    // 5、默认关闭 LED
    val = readl(GPIO1_DR);
    val |= (1 << 3); 
    writel(val, GPIO1_DR);

    // 6、注册字符设备驱动
    // (1) 创建设备号 
    if(dtsled.major)  // 定义了设备号，直接注册
    {
        dtsled.devid = MKDEV(dtsled.major, 0);
        register_chrdev_region(dtsled.devid, NEWCHRLED_CNT, NEWCHRLED_NAME);
    }
    else        // 没有定义设备号，先申请再注册
    {
        alloc_chrdev_region(&dtsled.devid, 0, NEWCHRLED_CNT, NEWCHRLED_NAME); // 申请设备号
        dtsled.major = MAJOR(dtsled.devid);   // 获取主设备号
        dtsled.minor = MINOR(dtsled.devid);   // 获取次设备号
    }
    printk("newcheled major=%d,minor=%d\r\n",dtsled.major, dtsled.minor);

    // (2) 初始化 cdev, 绑定操作函数表
    dtsled.cdev.owner = THIS_MODULE;
    cdev_init(&dtsled.cdev, &dtsled_fops);

    // (3) 添加 cdev 
    cdev_add(&dtsled.cdev, dtsled.devid, NEWCHRLED_CNT);

    // (4) 创建类
    dtsled.class = class_create(THIS_MODULE, NEWCHRLED_NAME);

    // (5) 创建设备并加入类
    dtsled.device = device_create(dtsled.class, NULL, dtsled.devid, NULL, NEWCHRLED_NAME);
    if (IS_ERR(dtsled.device)) 
    {
        return PTR_ERR(dtsled.device);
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
    // 取消映射
    iounmap(IMX6U_CCM_CCGR1);
    iounmap(SW_MUX_GPIO1_IO03);    
    iounmap(SW_PAD_GPIO1_IO03);
    iounmap(GPIO1_DR);
    iounmap(GPIO1_GDIR);

    // 注销字符设备驱动
    cdev_del(&dtsled.cdev);
    unregister_chrdev_region(dtsled.devid, NEWCHRLED_CNT);
    device_destroy(dtsled.class, dtsled.devid);
    class_destroy(dtsled.class);
}   

// 注册模块出入口
module_init(led_init);
module_exit(led_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("lincait");